#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include "httplib.h"

#include <curl/curl.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "../source/catalog/retro_catalog_manager.h"
#include "../source/catalog/retro_layout.h"
#include "../source/config/config.h"
#include "../source/datasource/concat_data_source.h"
#include "../source/datasource/external_torrserver_backend.h"
#include "../source/datasource/remote_data_source.h"
#include "../source/installer/PortInstallPlanner.hpp"
#include "../source/net/http_client.h"
#include "../source/torrent/torrent_manager.h"
#include "../source/utils/archive_peek.h"
#include "../source/utils/archive_utils.h"
#include "../source/utils/log.h"
#include "../source/utils/switch_utils.h"

namespace fs = std::filesystem;

namespace util {
void cpuBoostBegin() {}
void cpuBoostEnd() {}
void backgroundBoostBegin() {}
void backgroundBoostEnd() {}
} // namespace util

extern "C" NVGcolor nvgRGBA(unsigned char r, unsigned char g, unsigned char b, unsigned char a) {
    NVGcolor c{};
    c.r = r / 255.0f;
    c.g = g / 255.0f;
    c.b = b / 255.0f;
    c.a = a / 255.0f;
    return c;
}

namespace brls {
Point::Point() : x(0.0f), y(0.0f) {}
} // namespace brls

namespace catalog {
RetroCatalogManager::RetroCatalogManager() = default;
RetroCatalogManager& RetroCatalogManager::instance() {
    static RetroCatalogManager inst;
    return inst;
}
std::string RetroCatalogManager::getTargetDir(const std::string& id) const {
    return "sdmc:/tico/roms/" + id;
}
} // namespace catalog

namespace config {
ConfigManager::ConfigManager() = default;
ConfigManager& ConfigManager::instance() {
    static ConfigManager inst;
    return inst;
}
std::string ConfigManager::getRetroCustomPath() const {
    return "";
}
} // namespace config

namespace {

int g_failures = 0;

void check(bool cond, const std::string& label) {
    if (cond) {
        std::printf("PASS: %s\n", label.c_str());
    } else {
        std::printf("FAIL: %s\n", label.c_str());
        ++g_failures;
    }
}

struct MockFileEntry {
    std::string path;
    std::vector<uint8_t> data;
    bool force_http200_no_range = false;
    bool force_404 = false;
    int delay_ms = 0;
};

struct MockTorrServerState {
    std::mutex mtx;
    std::string hash = "0123456789abcdef0123456789abcdef01234567";
    std::map<int, MockFileEntry> files; // 1-based TorrServer indices
    int pending_get_responses = 0;      // how many action=get calls return without file_stats
    bool infinite_pending = false;
    int get_calls = 0;
    bool require_auth = false;
    std::string expected_auth_header;
    std::string last_auth_header;
    std::string custom_list_response;
    bool removed = false;
};

std::string buildFileStatsJson(const MockTorrServerState& st) {
    std::ostringstream oss;
    oss << "[";
    bool first = true;
    for (const auto& [id, f] : st.files) {
        if (!first) oss << ",";
        first = false;
        // Escape backslash and quotes for JSON
        std::string escaped_path;
        for (char ch : f.path) {
            if (ch == '\\') escaped_path += "\\\\";
            else if (ch == '"') escaped_path += "\\\"";
            else if (ch == '&') escaped_path += "\\u0026";
            else escaped_path.push_back(ch);
        }
        oss << "{\"id\":" << id << ",\"path\":\"" << escaped_path << "\",\"length\":" << f.data.size() << "}";
    }
    oss << "]";
    return oss.str();
}

std::vector<uint8_t> readFileBytes(const fs::path& p) {
    std::ifstream ifs(p, std::ios::binary);
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
}

bool filesEqual(const fs::path& a, const std::vector<uint8_t>& expected) {
    if (!fs::exists(a)) return false;
    return readFileBytes(a) == expected;
}

// Adapter mirroring BackendDataSource over ExternalTorrServerBackend without linking CustomEngineBackend.
class ExternalBackendSource : public datasource::IDataSource {
public:
    explicit ExternalBackendSource(const std::string& url) {
        datasource::BackendConfig cfg;
        cfg.remote_url = url;
        cfg.timeout_sec = 5;
        cfg.retry_count = 1;
        backend_ = std::make_unique<datasource::ExternalTorrServerBackend>(cfg);
    }
    ~ExternalBackendSource() override { close(); }

    void setCancelFlag(const std::atomic<bool>* flag) override {
        backend_->setCancelFlag(flag);
    }
    bool open(const std::string& hash, int file_index) override {
        datasource::ContentRequest req;
        req.info_hash = hash;
        req.file_index = file_index;
        opened_ = backend_->open(req);
        if (opened_) size_ = backend_->status().total_size;
        return opened_;
    }
    size_t read(uint64_t offset, void* buf, size_t size) override {
        if (!opened_) return 0;
        const std::int64_t n = backend_->read(static_cast<std::int64_t>(offset), buf, static_cast<std::int64_t>(size));
        return n > 0 ? static_cast<size_t>(n) : 0;
    }
    uint64_t totalSize() const override { return size_; }
    bool isAvailable() const override { return backend_->isAvailable(); }
    datasource::ReadFailureKind lastReadFailure() const override { return backend_->lastReadFailure(); }
    bool shouldFallbackOnReadFailure() const override { return backend_->shouldFallbackOnReadFailure(); }
    datasource::SourceType type() const override { return datasource::SourceType::Remote; }
    void close() override {
        if (opened_) {
            backend_->close();
            opened_ = false;
        }
        size_ = 0;
    }
    datasource::ExternalTorrServerBackend& backend() { return *backend_; }

private:
    std::unique_ptr<datasource::ExternalTorrServerBackend> backend_;
    uint64_t size_ = 0;
    bool opened_ = false;
};

} // namespace

int main() {
    g_appExiting.store(false);
    curl_global_init(CURL_GLOBAL_DEFAULT);

    const fs::path tmp_root = fs::temp_directory_path() / "tsnx_remote_torrserver_test";
    std::error_code ec;
    fs::remove_all(tmp_root, ec);
    fs::create_directories(tmp_root / "src_mod" / "atmosphere" / "contents" / "0100000000001000" / "romfs", ec);
    fs::create_directories(tmp_root / "src_split" / "data", ec);

    // Prepare sample payloads for ZIP archives
    std::vector<uint8_t> mod_payload(64 * 1024);
    for (size_t i = 0; i < mod_payload.size(); ++i) {
        mod_payload[i] = static_cast<uint8_t>((i * 37 + 11) & 0xFF);
    }
    {
        std::ofstream ofs(tmp_root / "src_mod" / "atmosphere" / "contents" / "0100000000001000" / "romfs" / "patch.bin",
                          std::ios::binary);
        ofs.write(reinterpret_cast<const char*>(mod_payload.data()), static_cast<std::streamsize>(mod_payload.size()));
    }
    const std::string readme_text = "Mod & Translation Pack\n";
    {
        std::ofstream ofs(tmp_root / "src_mod" / "readme.txt", std::ios::binary);
        ofs.write(readme_text.data(), static_cast<std::streamsize>(readme_text.size()));
    }

    const fs::path single_zip_path = tmp_root / "mod_pack.zip";
    {
        std::string zip_err;
        auto cancel = std::make_shared<std::atomic<bool>>(false);
        bool created = util::createZipArchive(
            single_zip_path.string(),
            {(tmp_root / "src_mod").string()},
            (tmp_root / "src_mod").string(),
            nullptr,
            cancel,
            zip_err,
            false);
        check(created, "setup: create single test ZIP via util::createZipArchive (" + zip_err + ")");
    }
    std::vector<uint8_t> single_zip_bytes = readFileBytes(single_zip_path);

    // Split ZIP payload (> 100 KB so we verify chunked reads + ConcatDataSource boundary crossing)
    std::vector<uint8_t> split_file_a(70 * 1024);
    std::vector<uint8_t> split_file_b(50 * 1024);
    for (size_t i = 0; i < split_file_a.size(); ++i) split_file_a[i] = static_cast<uint8_t>((i * 13 + 3) & 0xFF);
    for (size_t i = 0; i < split_file_b.size(); ++i) split_file_b[i] = static_cast<uint8_t>((i * 29 + 7) & 0xFF);
    {
        std::ofstream oa(tmp_root / "src_split" / "data" / "track01.bin", std::ios::binary);
        oa.write(reinterpret_cast<const char*>(split_file_a.data()), static_cast<std::streamsize>(split_file_a.size()));
        std::ofstream ob(tmp_root / "src_split" / "data" / "sub.dat", std::ios::binary);
        ob.write(reinterpret_cast<const char*>(split_file_b.data()), static_cast<std::streamsize>(split_file_b.size()));
    }
    const fs::path split_zip_path = tmp_root / "split_base.zip";
    {
        std::string zip_err;
        auto cancel = std::make_shared<std::atomic<bool>>(false);
        bool created = util::createZipArchive(
            split_zip_path.string(),
            {(tmp_root / "src_split").string()},
            (tmp_root / "src_split").string(),
            nullptr,
            cancel,
            zip_err,
            true); // store_only so split archive size is substantial
        check(created, "setup: create split test ZIP (" + zip_err + ")");
    }
    std::vector<uint8_t> split_zip_bytes = readFileBytes(split_zip_path);
    const size_t split_mid = split_zip_bytes.size() / 2;
    std::vector<uint8_t> vol1_bytes(split_zip_bytes.begin(), split_zip_bytes.begin() + static_cast<std::ptrdiff_t>(split_mid));
    std::vector<uint8_t> vol2_bytes(split_zip_bytes.begin() + static_cast<std::ptrdiff_t>(split_mid), split_zip_bytes.end());

    // Synthetic tail + full-file test payloads
    std::vector<uint8_t> tiny_http200_bytes = {'H', 'E', 'L', 'L', 'O', '-', '2', '0', '0', '!'};
    std::vector<uint8_t> multi_chunk_bytes(256 * 1024 + 137);
    for (size_t i = 0; i < multi_chunk_bytes.size(); ++i) {
        multi_chunk_bytes[i] = static_cast<uint8_t>((i ^ (i >> 8)) & 0xFF);
    }

    MockTorrServerState state;
    state.files[1] = {"Mods/RU Pack & Fix/mod_pack.zip", single_zip_bytes, false, false, 0};
    state.files[2] = {"Split/game.zip.001", vol1_bytes, false, false, 0};
    state.files[3] = {"Split/game.zip.002", vol2_bytes, false, false, 0};
    state.files[4] = {"Fallback/tiny.txt", tiny_http200_bytes, true, false, 0};
    state.files[5] = {"Large/chunked.bin", multi_chunk_bytes, false, false, 0};
    state.files[404] = {"Missing/not_found.zip", {}, false, true, 0};
    state.files[999] = {"Slow/hang.bin", tiny_http200_bytes, false, false, 5000};

    httplib::Server svr;

    svr.Get("/echo", [&](const httplib::Request&, httplib::Response& res) {
        res.status = 200;
        res.set_content("TorrServer MatriX.134", "text/plain");
    });

    svr.Post("/torrents", [&](const httplib::Request& req, httplib::Response& res) {
        std::lock_guard<std::mutex> lk(state.mtx);
        if (req.has_header("Authorization")) {
            state.last_auth_header = req.get_header_value("Authorization");
        }
        if (state.require_auth && state.last_auth_header != state.expected_auth_header) {
            res.status = 401;
            res.set_content("Unauthorized", "text/plain");
            return;
        }

        if (req.body.find("\"action\":\"add\"") != std::string::npos) {
            res.status = 200;
            res.set_content("{\"hash\":\"" + state.hash + "\",\"name\":\"Mock Release\"}", "application/json");
            return;
        }
        if (req.body.find("\"action\":\"get\"") != std::string::npos) {
            ++state.get_calls;
            if (state.infinite_pending || state.get_calls <= state.pending_get_responses) {
                res.status = 200;
                res.set_content(
                    "{\"hash\":\"" + state.hash + "\",\"name\":\"Mock Release\",\"stat_string\":\"Torrent getting info\",\"torrent_size\":12345}",
                    "application/json");
                return;
            }
            const std::string stats = buildFileStatsJson(state);
            res.status = 200;
            res.set_content(
                "{\"hash\":\"" + state.hash + "\",\"name\":\"Mock Release\",\"stat_string\":\"Torrent working\",\"file_stats\":" + stats + "}",
                "application/json");
            return;
        }
        if (req.body.find("\"action\":\"list\"") != std::string::npos) {
            if (!state.custom_list_response.empty()) {
                res.status = 200;
                res.set_content(state.custom_list_response, "application/json");
                return;
            }
            const std::string stats = buildFileStatsJson(state);
            res.status = 200;
            res.set_content(
                "[{\"hash\":\"" + state.hash + "\",\"name\":\"Mock Release\",\"stat_string\":\"Torrent working\","
                "\"torrent_size\":1024,\"loaded_size\":512,\"total_peers\":9,\"active_peers\":4,\"half_open_peers\":2,"
                "\"download_speed\":1048576,\"file_stats\":" + stats + "}]",
                "application/json");
            return;
        }
        if (req.body.find("\"action\":\"rem\"") != std::string::npos ||
            req.body.find("\"action\":\"drop\"") != std::string::npos) {
            state.removed = true;
            res.status = 200;
            res.set_content("{}", "application/json");
            return;
        }
        res.status = 400;
    });

    svr.Get(R"(/stream.*)", [&](const httplib::Request& req, httplib::Response& res) {
        int idx = -1;
        if (req.has_param("index")) {
            idx = std::atoi(req.get_param_value("index").c_str());
        } else if (req.has_param("file")) {
            idx = std::atoi(req.get_param_value("file").c_str());
        }

        MockFileEntry entry;
        {
            std::lock_guard<std::mutex> lk(state.mtx);
            auto it = state.files.find(idx);
            if (it == state.files.end()) {
                res.status = 404;
                res.set_content("file index not found in mock torrserver", "text/plain");
                return;
            }
            entry = it->second;
        }

        if (entry.force_404) {
            res.status = 404;
            res.set_content("not found body of length 29", "text/plain");
            return;
        }

        if (entry.delay_ms > 0) {
            for (int slept = 0; slept < entry.delay_ms; slept += 50) {
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
                if (!svr.is_running()) break;
            }
        }

        if (entry.force_http200_no_range || req.ranges.empty()) {
            res.status = 200;
            std::string body(reinterpret_cast<const char*>(entry.data.data()), entry.data.size());
            res.set_content(std::move(body), "application/octet-stream");
            return;
        }

        const auto range_pair = req.ranges[0];
        const ssize_t r_start = range_pair.first;
        if (entry.data.empty() || (r_start >= 0 && static_cast<size_t>(r_start) >= entry.data.size())) {
            res.status = 416;
            return;
        }

        // cpp-httplib's Server::apply_ranges slices res.body and emits Content-Range
        // automatically whenever res.status == 206 and !req.ranges.empty().
        res.status = 206;
        std::string full_body(reinterpret_cast<const char*>(entry.data.data()), entry.data.size());
        res.set_content(std::move(full_body), "application/octet-stream");
    });

    const int port = svr.bind_to_any_port("127.0.0.1");
    check(port > 0, "mock TorrServer bound to ephemeral port " + std::to_string(port));
    std::thread server_thread([&]() { svr.listen_after_bind(); });
    const std::string base_url = "http://127.0.0.1:" + std::to_string(port);

    // Give httplib listener a moment to enter accept loop.
    std::this_thread::sleep_for(std::chrono::milliseconds(50));

    // -------------------------------------------------------------------------
    // Test 1: TorrentManager::parseTorrentFilesJson & fetchFilesFromServer
    // -------------------------------------------------------------------------
    {
        std::vector<torrent::TorrentFileInfo> pre;
        const std::string pending_json =
            "{\"hash\":\"" + state.hash + "\",\"stat_string\":\"Torrent getting info\",\"torrent_size\":99999}";
        check(!torrent::TorrentManager::parseTorrentFilesJson(pending_json, pre) && pre.empty(),
              "parseTorrentFilesJson ignores status object without file_stats");

        const std::string stats_json =
            "{\"file_stats\":[{\"id\":1,\"path\":\"Mods/RU \\u0026 Fix/mod.zip\",\"length\":4096},"
            "{\"id\":2,\"path\":\"Mods/readme.txt\",\"length\":128}]}";
        std::vector<torrent::TorrentFileInfo> parsed;
        check(torrent::TorrentManager::parseTorrentFilesJson(stats_json, parsed) && parsed.size() == 2,
              "parseTorrentFilesJson parses 1-based file_stats entries");
        if (parsed.size() == 2) {
            check(parsed[0].index == 1 && parsed[0].name == "Mods/RU & Fix/mod.zip" && parsed[0].size == 4096,
                  "parseTorrentFilesJson preserves 1-based id=1 and decodes \\u0026 -> &");
            check(parsed[1].index == 2 && parsed[1].name == "Mods/readme.txt" && parsed[1].size == 128,
                  "parseTorrentFilesJson preserves 1-based id=2");
        }
    }

    {
        {
            std::lock_guard<std::mutex> lk(state.mtx);
            state.pending_get_responses = 2;
            state.infinite_pending = false;
            state.get_calls = 0;
        }
        std::vector<torrent::TorrentFileInfo> files;
        std::atomic<bool> cancel{false};
        std::atomic<bool> pause{false};
        std::string err;
        bool ok = torrent::TorrentManager::fetchFilesFromServer(
            base_url,
            "magnet:?xt=urn:btih:" + state.hash,
            state.hash,
            files,
            &cancel,
            &pause,
            10,
            &err,
            true);
        check(ok && files.size() == 7,
              "fetchFilesFromServer polls past Torrent getting info and fetches 1-based file_stats");
        if (!files.empty()) {
            check(files[0].index == 1 && files[0].name == "Mods/RU Pack & Fix/mod_pack.zip" &&
                      static_cast<size_t>(files[0].size) == single_zip_bytes.size(),
                  "fetchFilesFromServer decodes \\u0026 and preserves 1-based index=1");
        }
    }

    {
        {
            std::lock_guard<std::mutex> lk(state.mtx);
            state.infinite_pending = true;
            state.get_calls = 0;
        }
        std::vector<torrent::TorrentFileInfo> files;
        std::atomic<bool> cancel{false};
        std::atomic<bool> pause{false};
        std::string err;
        std::thread canceler([&]() {
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
            cancel.store(true);
        });
        auto t0 = std::chrono::steady_clock::now();
        bool ok = torrent::TorrentManager::fetchFilesFromServer(
            base_url,
            "magnet:?xt=urn:btih:" + state.hash,
            state.hash,
            files,
            &cancel,
            &pause,
            30,
            &err,
            true);
        auto elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - t0).count();
        canceler.join();
        check(!ok && elapsed_ms < 2000,
              "fetchFilesFromServer cancels quickly when cancel flag flips (" + std::to_string(elapsed_ms) + " ms)");
        {
            std::lock_guard<std::mutex> lk(state.mtx);
            state.infinite_pending = false;
            state.pending_get_responses = 0;
        }
    }

    // Basic auth propagation test + clean reset
    {
        {
            std::lock_guard<std::mutex> lk(state.mtx);
            state.require_auth = true;
            state.expected_auth_header = "Basic dXNlcjpzZWNyZXQ="; // user:secret
            state.last_auth_header.clear();
        }
        net::setServerAuth(base_url, "user", "secret");
        std::vector<torrent::TorrentFileInfo> files;
        std::atomic<bool> cancel{false};
        std::string err;
        bool ok = torrent::TorrentManager::fetchFilesFromServer(
            base_url,
            "magnet:?xt=urn:btih:" + state.hash,
            state.hash,
            files,
            &cancel,
            nullptr,
            5,
            &err,
            true);
        std::string got_auth;
        {
            std::lock_guard<std::mutex> lk(state.mtx);
            got_auth = state.last_auth_header;
            state.require_auth = false;
        }
        net::setServerAuth("", "", "");
        check(ok && got_auth == "Basic dXNlcjpzZWNyZXQ=",
              "fetchFilesFromServer sends TorrServer Basic auth header via net::setServerAuth");
    }

    // Remove torrent test via TorrentManager API
    {
        torrent::TorrentManager tm;
        tm.setServerUrl(base_url);
        {
            std::lock_guard<std::mutex> lk(state.mtx);
            state.removed = false;
        }
        bool rem_ok = tm.removeTorrentByHash(state.hash);
        bool server_saw_rem = false;
        {
            std::lock_guard<std::mutex> lk(state.mtx);
            server_saw_rem = state.removed;
        }
        check(rem_ok && server_saw_rem, "TorrentManager::removeTorrentByHash sends rem/drop to remote server");
    }

    // -------------------------------------------------------------------------
    // Test 2: RemoteDataSource + ExternalTorrServerBackend
    // -------------------------------------------------------------------------
    {
        // Multi-chunk 256KB+ read + random tail offset read via ExternalTorrServerBackend
        ExternalBackendSource src(base_url);
        src.backend().open({state.hash, "", "", 5});
        check(src.backend().type() == datasource::BackendType::ExternalTorrServer,
              "ExternalTorrServerBackend reports BackendType::ExternalTorrServer");
        check(src.backend().status().total_size == multi_chunk_bytes.size(),
              "resolveFileSize parses HTTP 206 Content-Range total size (ignoring Content-Length: 1)");

        std::vector<uint8_t> buf(multi_chunk_bytes.size());
        size_t n_first = src.backend().read(0, buf.data(), buf.size());
        check(n_first == multi_chunk_bytes.size() && buf == multi_chunk_bytes,
              "ExternalTorrServerBackend multi-chunk sequential read matches byte-for-byte");

        const uint64_t tail_off = multi_chunk_bytes.size() - 512;
        std::vector<uint8_t> tail(512);
        std::int64_t n_tail = src.backend().read(static_cast<std::int64_t>(tail_off), tail.data(), tail.size());
        std::vector<uint8_t> expected_tail(multi_chunk_bytes.begin() + static_cast<std::ptrdiff_t>(tail_off),
                                           multi_chunk_bytes.end());
        check(n_tail == 512 && tail == expected_tail,
              "ExternalTorrServerBackend random tail range read matches byte-for-byte");
        src.backend().close();
    }

    {
        // HTTP 200 full-file fallback when server ignores Range header (offset == 0)
        datasource::RemoteDataSource rds(base_url);
        rds.setTimeout(5);
        rds.setRetryCount(1);
        check(rds.open(state.hash, 4), "RemoteDataSource opens tiny HTTP-200-only file");
        check(rds.totalSize() == tiny_http200_bytes.size(),
              "RemoteDataSource resolves HTTP 200 Content-Length");
        std::vector<uint8_t> out(tiny_http200_bytes.size());
        size_t got = rds.read(0, out.data(), out.size());
        check(got == tiny_http200_bytes.size() && out == tiny_http200_bytes,
              "RemoteDataSource accepts HTTP 200 full-file read from offset 0");
        rds.close();
    }

    {
        // Lock-free cancellation during delayed stream request (must abort far sooner than 5s server delay)
        datasource::BackendConfig cfg;
        cfg.remote_url = base_url;
        cfg.timeout_sec = 30;
        cfg.retry_count = 1;
        datasource::ExternalTorrServerBackend backend(cfg);
        std::atomic<bool> cancel{false};
        backend.setCancelFlag(&cancel);
        std::thread canceler([&]() {
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
            cancel.store(true);
        });
        auto t0 = std::chrono::steady_clock::now();
        bool opened = backend.open({state.hash, "", "", 999});
        if (opened) {
            uint8_t tmp[16];
            std::int64_t n = backend.read(0, tmp, sizeof(tmp));
            (void)n;
        }
        backend.close();
        auto elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - t0).count();
        canceler.join();
        check(elapsed_ms < 2000,
              "ExternalTorrServerBackend lock-free cancel aborts stalled transfer promptly (" +
                  std::to_string(elapsed_ms) + " ms)");
    }

    {
        // HTTP 404 NotFound404 propagation + bounded abort in peekArchiveFromSource / extractArchiveFromSource
        datasource::RemoteDataSource rds(base_url);
        rds.setTimeout(3);
        rds.setRetryCount(1);
        rds.open(state.hash, 404);
        uint8_t tmp[64];
        size_t n = rds.read(0, tmp, sizeof(tmp));
        check(n == 0 && rds.lastReadFailure() == datasource::ReadFailureKind::NotFound404,
              "RemoteDataSource reports NotFound404 on missing TorrServer file");

        auto cancel = std::make_shared<std::atomic<bool>>(false);
        auto pause = std::make_shared<std::atomic<bool>>(false);
        util::ArchivePeek peek;
        std::string perr;
        auto t0 = std::chrono::steady_clock::now();
        bool pok = util::peekArchiveFromSource(&rds, 4096, cancel, peek, perr);
        std::string xerr;
        bool xok = util::extractArchiveFromSource(&rds, 4096, (tmp_root / "out_404").string(), nullptr, cancel, pause, xerr);
        auto elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - t0).count();
        rds.close();
        check(!pok && !xok && elapsed_ms < 2000,
              "peek/extractArchiveFromSource abort immediately on Remote NotFound404 (" +
                  std::to_string(elapsed_ms) + " ms)");
    }

    // -------------------------------------------------------------------------
    // Test 3: Streaming archive peek & extract with 1-based TorrServer indices
    // -------------------------------------------------------------------------
    {
        ExternalBackendSource src(base_url);
        check(src.open(state.hash, 1), "ExternalBackendSource opens 1-based single ZIP at index=1");
        auto cancel = std::make_shared<std::atomic<bool>>(false);
        auto pause = std::make_shared<std::atomic<bool>>(false);

        util::ArchivePeek peek;
        std::string perr;
        bool pok = util::peekArchiveFromSource(&src, src.totalSize(), cancel, peek, perr);
        check(pok && peek.format == "zip" && !peek.entries.empty(),
              "util::peekArchiveFromSource inspects single ZIP from Remote source (idx=1): " + perr);

        const fs::path out_dir = tmp_root / "out_single";
        std::string xerr;
        bool xok = util::extractArchiveFromSource(&src, src.totalSize(), out_dir.string(), nullptr, cancel, pause, xerr);
        src.close();
        check(xok, "util::extractArchiveFromSource extracts single ZIP from Remote source: " + xerr);
        check(filesEqual(out_dir / "atmosphere" / "contents" / "0100000000001000" / "romfs" / "patch.bin", mod_payload),
              "extracted Atmosphere mod patch.bin matches byte-for-byte");
        std::vector<uint8_t> readme_vec(readme_text.begin(), readme_text.end());
        check(filesEqual(out_dir / "readme.txt", readme_vec),
              "extracted readme.txt matches byte-for-byte");
    }

    {
        ExternalBackendSource base_src(base_url);
        std::vector<datasource::ConcatDataSource::Volume> vols = {
            {2, static_cast<uint64_t>(vol1_bytes.size())},
            {3, static_cast<uint64_t>(vol2_bytes.size())}
        };
        datasource::ConcatDataSource concat(&base_src, state.hash, vols);
        check(concat.open(state.hash, 2) && concat.type() == datasource::SourceType::Remote,
              "ConcatDataSource opens 2-volume Remote archive (1-based indices 2 & 3)");

        auto cancel = std::make_shared<std::atomic<bool>>(false);
        auto pause = std::make_shared<std::atomic<bool>>(false);
        util::ArchivePeek peek;
        std::string perr;
        bool pok = util::peekArchiveFromSource(&concat, concat.totalSize(), cancel, peek, perr);
        check(pok && peek.format == "zip" && peek.entries.size() >= 2,
              "util::peekArchiveFromSource inspects 2-volume ZIP over ConcatDataSource(Remote): " + perr);

        const fs::path out_dir = tmp_root / "out_split";
        std::string xerr;
        bool xok = util::extractArchiveFromSource(&concat, concat.totalSize(), out_dir.string(), nullptr, cancel, pause, xerr);
        concat.close();
        check(xok, "util::extractArchiveFromSource extracts 2-volume ZIP over ConcatDataSource(Remote): " + xerr);
        check(filesEqual(out_dir / "data" / "track01.bin", split_file_a) &&
                  filesEqual(out_dir / "data" / "sub.dat", split_file_b),
              "extracted split archive contents match byte-for-byte across volume boundary");
    }

    // -------------------------------------------------------------------------
    // Test 4: PortInstallPlanner & retro::planLayout with 1-based indices
    // -------------------------------------------------------------------------
    {
        std::vector<torrent::TorrentFileInfo> port_files = {
            {1, "MaxPayne/readme.txt", 1024ULL, true},
            {2, "MaxPayne/switch/maxpayne/data.zip", 50ULL * 1024 * 1024, true},
            {3, "MaxPayne/switch/maxpayne/config.ini", 2048ULL, true},
            {4, "MaxPayne/MaxPayne.nsp", 12ULL * 1024 * 1024, true},
        };
        std::map<int, const torrent::TorrentFileInfo*> file_by_index;
        for (const auto& f : port_files) file_by_index[f.index] = &f;

        auto plan = installer::PortInstallPlanner::instance().analyze("MaxPayne-NX", port_files, "ru");
        check(plan.is_port, "PortInstallPlanner plans release with 1-based TorrServer indices");

        bool all_indices_resolved = true;
        for (int idx : plan.getFilesForVariant(plan.default_variant_index, false)) {
            if (file_by_index.find(idx) == file_by_index.end()) all_indices_resolved = false;
        }
        for (const auto& arch : plan.getArchivesForVariant(plan.default_variant_index, false)) {
            for (int v : arch.volume_indices) {
                if (file_by_index.find(v) == file_by_index.end()) all_indices_resolved = false;
            }
        }
        check(all_indices_resolved && !plan.forwardersForVariant(plan.default_variant_index).empty(),
              "PortInstallPlanner preserves exact 1-based indices for archive, loose file, and forwarder NSP");
    }

    {
        catalog::RetroConsoleInfo console;
        console.id = "psx";
        console.tico_slug = "psx";
        console.route = catalog::RetroRoute::Tico;
        console.disc_based = true;
        console.supports_m3u = true;
        console.keep_archives = false;
        console.launch_extensions = {".cue", ".chd", ".iso"};

        std::vector<catalog::retro::TorrentFileRef> refs = {
            {1, "Game (RU)/cover.jpg", 12345},
            {2, "Game (RU)/Disc 1/Game.cue", 256},
            {3, "Game (RU)/Disc 1/Game.bin", 400 * 1024 * 1024ULL},
        };
        std::map<int, const catalog::retro::TorrentFileRef*> ref_by_index;
        for (const auto& r : refs) ref_by_index[r.index] = &r;

        catalog::retro::PathNaming naming;
        naming.component = [](const std::string& s) { return s; };
        naming.release_folder = [](const std::string& s) { return s; };

        auto rplan = catalog::retro::planLayout(console, "Game (RU)", refs, naming);
        bool resolved = !rplan.indices.empty();
        for (int idx : rplan.indices) {
            if (ref_by_index.find(idx) == ref_by_index.end()) resolved = false;
        }
        check(resolved && rplan.indices == std::vector<int>({2, 3}),
              "catalog::retro::planLayout preserves exact 1-based indices (2, 3)");
    }

    // -------------------------------------------------------------------------
    // Test 5: FluxTorrent / third-party TorrServer preloaded_bytes & connected_seeders
    // -------------------------------------------------------------------------
    {
        torrent::TorrentManager tm;
        tm.setServerUrl(base_url);

        // Case A: FluxTorrent 100% complete (no progress / loaded_size / bytes_read_*)
        {
            std::lock_guard<std::mutex> lk(state.mtx);
            state.custom_list_response =
                "[{\"hash\":\"" + state.hash + "\",\"name\":\"Flux Complete\",\"stat\":4,"
                "\"stat_string\":\"Torrent working\",\"torrent_size\":3200000000,"
                "\"preloaded_bytes\":3200000000,\"connected_seeders\":7,"
                "\"active_peers\":2,\"total_peers\":11}]";
        }
        auto listA = tm.getTorrentList();
        check(listA.size() == 1 &&
                  listA[0].percent_done >= 0.999f &&
                  listA[0].loaded_size == 3200000000ULL &&
                  listA[0].torrent_size == 3200000000ULL &&
                  listA[0].seeds == 7 &&
                  listA[0].peers == 2 &&
                  listA[0].known_peers == 11,
              "FluxTorrent 100% task uses preloaded_bytes and connected_seeders fallback");

        // Case B: FluxTorrent 50% partial
        {
            std::lock_guard<std::mutex> lk(state.mtx);
            state.custom_list_response =
                "[{\"hash\":\"" + state.hash + "\",\"name\":\"Flux Partial\",\"stat\":4,"
                "\"stat_string\":\"Torrent working\",\"torrent_size\":2000,"
                "\"preloaded_bytes\":1000,\"connected_seeders\":3}]";
        }
        auto listB = tm.getTorrentList();
        check(listB.size() == 1 &&
                  std::fabs(listB[0].percent_done - 0.5f) < 0.001f &&
                  listB[0].loaded_size == 1000ULL,
              "FluxTorrent 50% task computes 0.5 progress from preloaded_bytes");

        // Case C: Real TorrServer MatriX regression (loaded_size=0 with non-zero preloaded_bytes)
        {
            std::lock_guard<std::mutex> lk(state.mtx);
            state.custom_list_response =
                "[{\"hash\":\"" + state.hash + "\",\"name\":\"MatriX Preload\",\"stat\":4,"
                "\"stat_string\":\"Torrent working\",\"torrent_size\":1073741824,"
                "\"loaded_size\":0,\"preloaded_bytes\":16777216,\"active_seeds\":4}]";
        }
        auto listC = tm.getTorrentList();
        check(listC.size() == 1 &&
                  listC[0].percent_done == 0.0f &&
                  listC[0].loaded_size == 0ULL &&
                  listC[0].seeds == 4,
              "Real TorrServer MatriX with loaded_size=0 ignores preloaded_bytes buffer");

        {
            std::lock_guard<std::mutex> lk(state.mtx);
            state.custom_list_response.clear();
        }
    }

    svr.stop();
    if (server_thread.joinable()) server_thread.join();

    fs::remove_all(tmp_root, ec);
    curl_global_cleanup();

    std::printf("\nTotal failures: %d\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
