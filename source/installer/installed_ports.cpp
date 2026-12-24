#include "installed_ports.h"
#include "PortInstallPlanner.hpp"
#include "shared_settings_ownership.hpp"

#include "utils/app_paths.h"
#include "utils/log.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include <sys/stat.h>
#include <borealis/extern/nlohmann/json.hpp>

#ifdef __SWITCH__
#include <switch.h>
#include <mutex>
extern std::recursive_mutex g_switch_service_mutex;
#endif

namespace installer {

namespace {

std::string lowerAscii(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// Folders that must never be removed even when empty.
bool isKeptDir(const std::string& dir) {
    std::string d = lowerAscii(dir);
    for (char& c : d) {
        if (c == '\\') c = '/';
    }
    while (!d.empty() && d.back() == '/') d.pop_back();
    return d.empty() || d == "sdmc:" || d == "sdmc:/switch" || d == "." || d == "./switch" ||
           d == "sdmc:/atmosphere" || d == "sdmc:/atmosphere/contents" ||
           (d.size() == 2 && d[1] == ':');
}

std::string shortItemLabel(const std::string& path) {
    if (path.empty()) return "";
    size_t end = path.size();
    while (end > 0 && (path[end - 1] == '/' || path[end - 1] == '\\')) --end;
    if (end == 0) return "";
    size_t last = path.find_last_of("/\\", end - 1);
    if (last == std::string::npos) return path.substr(0, end);
    if (last == 0) return path.substr(1, end - 1);
    size_t prev = path.find_last_of("/\\", last - 1);
    if (prev == std::string::npos) return path.substr(0, end);
    return path.substr(prev + 1, end - (prev + 1));
}

} // namespace

InstalledPorts& InstalledPorts::instance() {
    static InstalledPorts inst;
    return inst;
}

std::string InstalledPorts::keyFor(const std::string& topic_id, const std::string& title) {
    if (!topic_id.empty()) {
        std::string k;
        for (char c : topic_id) {
            if (std::isalnum(static_cast<unsigned char>(c))) k += c;
        }
        if (!k.empty()) return k;
    }
    std::string k;
    for (char c : title) {
        if (std::isalnum(static_cast<unsigned char>(c))) k += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (k.size() >= 48) break;
    }
    return k.empty() ? "port" : "t_" + k;
}

std::string InstalledPorts::manifestPath(const std::string& key) const {
    return std::string(TSNX_DATA_DIR) + "/ports/" + key + ".json";
}

bool InstalledPorts::load(const std::string& key, InstalledPort& out) const {
    std::ifstream in(manifestPath(key), std::ios::binary);
    if (!in) return false;
    std::stringstream ss;
    ss << in.rdbuf();
    nlohmann::json j = nlohmann::json::parse(ss.str(), nullptr, false);
    if (j.is_discarded() || !j.is_object()) return false;
    out = InstalledPort();
    out.key = key;
    out.topic_id = j.value("topic_id", "");
    out.title = j.value("title", "");
    out.variant_id = j.value("variant", "");
    out.variant_title = j.value("variant_title", "");
    out.game = j.value("game", "");
    out.recipe_id = j.value("recipe", "");
    if (j.contains("version") && j["version"].is_string())
        out.version = j["version"].get<std::string>();
    if (j.contains("release_hash") && j["release_hash"].is_string())
        out.release_hash = j["release_hash"].get<std::string>();
    out.installed_at = static_cast<std::time_t>(j.value("installed_at", 0LL));
    if (j.contains("files") && j["files"].is_array()) {
        for (const auto& f : j["files"]) {
            if (f.is_string()) out.files.push_back(f.get<std::string>());
        }
    }
    if (j.contains("forwarders") && j["forwarders"].is_array()) {
        for (const auto& t : j["forwarders"]) {
            if (t.is_number_unsigned()) out.forwarder_tids.push_back(t.get<uint64_t>());
        }
    }
    return true;
}

bool InstalledPorts::repairLayout(const std::string& key, const PortLayoutRepair& repair, bool commit) {
    namespace fs = std::filesystem;
    InstalledPort port;
    if (!load(key, port) || port.files != repair.original || port.release_hash != repair.release ||
        !port.forwarder_tids.empty() || repair.moves.empty()) return false;
    const auto path = manifestPath(key);
    const auto backup = path + ".before-layout";
    const auto staged = path + ".layout-new";
    auto absent = [](const std::string& name) {
        std::error_code ec;
        return !fs::exists(name, ec) && !ec;
    };
    auto sized = [](const std::string& name, uint64_t size) {
        std::error_code ec;
        return fs::is_regular_file(name, ec) && fs::file_size(name, ec) == size && !ec;
    };
    if (!absent(backup) || !absent(staged)) return false;
    std::set<std::string> touched, targets;
    for (const auto& move : repair.moves) {
        touched.insert(lowerAscii(move.first));
        touched.insert(lowerAscii(move.second));
        if (!targets.insert(move.second).second || !absent(move.second) ||
            !sized(move.first, repair.expected.at(move.second))) return false;
    }
    std::set<std::string> owned(port.files.begin(), port.files.end());
    for (const auto& file : repair.expected) {
        if (targets.count(file.first)) continue;
        if (owned.count(file.first)) {
            if (!sized(file.first, file.second)) return false;
        } else {
            if (commit ? !sized(file.first, file.second) : !absent(file.first)) return false;
            port.files.push_back(file.first);
            touched.insert(lowerAscii(file.first));
        }
    }
    std::error_code ec;
    const auto dir = fs::path(path).parent_path();
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        if (it->path().extension() != ".json" || it->path().stem().string() == key) continue;
        InstalledPort other;
        if (!load(it->path().stem().string(), other)) return false;
        for (const auto& file : other.files) if (touched.count(lowerAscii(file))) return false;
    }
    if (ec) return false;
    if (!commit) return true;

    for (auto& file : port.files) {
        auto it = repair.moves.find(file);
        if (it != repair.moves.end()) file = it->second;
    }
    std::ifstream in(path, std::ios::binary);
    auto j = nlohmann::json::parse(in, nullptr, false);
    in.close();
    if (!j.is_object() || j["files"] != repair.original || j["release_hash"] != repair.release) return false;
    j["files"] = port.files;
    {
        std::ofstream out(staged, std::ios::binary);
        out << j.dump(1);
        out.close();
        if (!out) return false;
        std::ifstream verify(staged, std::ios::binary);
        if (nlohmann::json::parse(verify, nullptr, false) != j) return false;
    }
    auto next = repair.moves.begin();
    for (; next != repair.moves.end(); ++next) {
        fs::create_directories(fs::path(next->second).parent_path(), ec);
        if (ec || !absent(next->second)) break;
        fs::rename(next->first, next->second, ec);
        if (ec) break;
    }
    if (next == repair.moves.end()) {
        fs::rename(path, backup, ec);
        if (!ec) {
            fs::rename(staged, path, ec);
            if (!ec) return true;
            if (absent(path)) fs::rename(backup, path, ec);
        }
    }
    while (next != repair.moves.begin()) {
        --next;
        if (absent(next->first)) fs::rename(next->second, next->first, ec);
    }
    util::logLine("port layout: commit failed; inspect original and staged manifests before retry");
    return false;
}

std::vector<InstalledPort> InstalledPorts::list() const {
    std::vector<InstalledPort> out;
    std::error_code ec;
    const std::string dir = std::string(TSNX_DATA_DIR) + "/ports";
    if (!std::filesystem::is_directory(dir, ec)) return out;
    for (const auto& e : std::filesystem::directory_iterator(dir, ec)) {
        if (e.path().extension() != ".json") continue;
        InstalledPort p;
        if (load(e.path().stem().string(), p)) out.push_back(std::move(p));
    }
    return out;
}

uint64_t InstalledPorts::sizeOnDisk(const InstalledPort& port, size_t* existing_files,
                                    const std::function<bool()>& shouldCancel) {
    uint64_t total = 0;
    size_t count = 0;
    size_t checked = 0;
    for (const auto& f : port.files) {
        if (shouldCancel && shouldCancel()) break;
        struct stat st;
        if (stat(f.c_str(), &st) == 0) {
            total += static_cast<uint64_t>(st.st_size);
            ++count;
        }
#ifdef __SWITCH__
        if ((++checked & 63) == 0) {
            svcSleepThread(0);
        }
#else
        (void)checked;
#endif
    }
    if (existing_files) *existing_files = count;
    return total;
}

bool InstalledPorts::isInstalled(const std::string& topic_id, const std::string& title) {
    std::lock_guard<std::mutex> lk(mtx_);
    if (!keys_loaded_) {
        keys_loaded_ = true;
        std::error_code ec;
        const std::string dir = std::string(TSNX_DATA_DIR) + "/ports";
        if (std::filesystem::is_directory(dir, ec)) {
            for (const auto& e : std::filesystem::directory_iterator(dir, ec)) {
                if (e.path().extension() == ".json") keys_.insert(e.path().stem().string());
            }
        }
    }
    return keys_.count(keyFor(topic_id, title)) > 0;
}

void InstalledPorts::rememberKey(const std::string& key, bool installed) {
    std::lock_guard<std::mutex> lk(mtx_);
    if (installed) keys_.insert(key);
    else keys_.erase(key);
}

size_t InstalledPorts::saveReplacing(const InstalledPort& port) {
    InstalledPort fresh = port;
    if (fresh.key.empty()) fresh.key = keyFor(fresh.topic_id, fresh.title);
    std::sort(fresh.files.begin(), fresh.files.end());
    fresh.files.erase(std::unique(fresh.files.begin(), fresh.files.end()), fresh.files.end());

    size_t removed = 0;
    InstalledPort old;
    if (load(fresh.key, old)) {
        std::set<std::string> keep;
        for (const auto& f : fresh.files) keep.insert(lowerAscii(f));
        std::vector<std::string> stale;
        for (const auto& f : old.files) {
            if (!keep.count(lowerAscii(f))) stale.push_back(f);
        }
        removed = removeFilesAndEmptyDirs(withoutFilesOfOtherPorts(fresh.key, stale));
        if (removed > 0) {
            util::logLine("installed_ports: removed " + std::to_string(removed) + " files of the previous version of " + fresh.key);
        }
    }

    nlohmann::json j;
    j["topic_id"] = fresh.topic_id;
    j["title"] = fresh.title;
    j["variant"] = fresh.variant_id;
    j["variant_title"] = fresh.variant_title;
    j["game"] = fresh.game;
    j["recipe"] = fresh.recipe_id;
    j["version"] = fresh.version;
    j["release_hash"] = fresh.release_hash;
    j["installed_at"] = static_cast<long long>(fresh.installed_at ? fresh.installed_at : std::time(nullptr));
    j["files"] = fresh.files;
    j["forwarders"] = fresh.forwarder_tids;

    std::error_code ec;
    std::filesystem::create_directories(std::string(TSNX_DATA_DIR) + "/ports", ec);
    const std::string path = manifestPath(fresh.key);
    const std::string tmp = path + ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        out << j.dump(1);
    }
    std::filesystem::remove(path, ec);
    std::filesystem::rename(tmp, path, ec);
    if (ec) util::logLine("installed_ports: cannot save " + path + ": " + ec.message());
    else {
        rememberKey(fresh.key, true);
        util::logLine("installed_ports: saved " + path + " (" + std::to_string(fresh.files.size()) + " files)");
    }
    return removed;
}

size_t removeFilesAndEmptyDirs(
    const std::vector<std::string>& paths,
    const std::function<void(UninstallStage stage, size_t done, size_t total, const std::string& item)>& on_progress,
    const std::function<bool()>& shouldCancel,
    bool* out_cancelled) {
    if (out_cancelled) *out_cancelled = false;
    size_t removed = 0;
    std::set<std::string> dirs;
    const size_t totalPaths = paths.size();
    auto lastEmit = std::chrono::steady_clock::now() - std::chrono::milliseconds(100);
    auto maybeEmit = [&](UninstallStage stage, size_t done, size_t total, const std::string& path) {
        if (!on_progress) return;
        const auto now = std::chrono::steady_clock::now();
        if (done == 1 || done >= total || (now - lastEmit) >= std::chrono::milliseconds(50)) {
            lastEmit = now;
            on_progress(stage, done, total, shortItemLabel(path));
        }
    };

    for (size_t i = 0; i < totalPaths; ++i) {
        if ((i & 31) == 0 && shouldCancel && shouldCancel()) {
            if (out_cancelled) *out_cancelled = true;
            return removed;
        }
        const std::string& p = paths[i];
        std::error_code ec;
        if (std::filesystem::is_regular_file(p, ec) && std::filesystem::remove(p, ec)) ++removed;
        std::string d = p;
        size_t slash;
        while ((slash = d.find_last_of("/\\")) != std::string::npos && slash > 0) {
            d = d.substr(0, slash);
            if (isKeptDir(d)) break;
            dirs.insert(d);
        }
        maybeEmit(UninstallStage::DeletingFiles, i + 1, totalPaths, p);
#ifdef __SWITCH__
        if (((i + 1) & 63) == 0) svcSleepThread(0);
#endif
    }
    // Deepest first, so children go before parents.
    std::vector<std::string> ordered(dirs.begin(), dirs.end());
    std::sort(ordered.begin(), ordered.end(), [](const std::string& a, const std::string& b) {
        auto sepCount = [](const std::string& s) {
            return std::count_if(s.begin(), s.end(), [](char c) { return c == '/' || c == '\\'; });
        };
        return sepCount(a) > sepCount(b);
    });
    const size_t totalDirs = ordered.size();
    lastEmit = std::chrono::steady_clock::now() - std::chrono::milliseconds(100);
    for (size_t i = 0; i < totalDirs; ++i) {
        if ((i & 31) == 0 && shouldCancel && shouldCancel()) {
            if (out_cancelled) *out_cancelled = true;
            return removed;
        }
        const std::string& d = ordered[i];
        std::error_code ec;
        if (std::filesystem::is_directory(d, ec) && std::filesystem::is_empty(d, ec)) {
            std::filesystem::remove(d, ec);
        }
        maybeEmit(UninstallStage::CleaningDirs, i + 1, totalDirs, d);
#ifdef __SWITCH__
        if (((i + 1) & 63) == 0) svcSleepThread(0);
#endif
    }
    return removed;
}

std::vector<std::string> InstalledPorts::withoutFilesOfOtherPorts(const std::string& key,
                                                                  const std::vector<std::string>& files) const {
    std::set<std::string> shared;
    std::error_code ec;
    const std::string dir = std::string(TSNX_DATA_DIR) + "/ports";
    if (std::filesystem::is_directory(dir, ec)) {
        for (const auto& e : std::filesystem::directory_iterator(dir, ec)) {
            if (e.path().extension() != ".json") continue;
            const std::string other = e.path().stem().string();
            if (other == key) continue;
            InstalledPort p;
            if (!load(other, p)) continue;
            for (const auto& f : p.files) shared.insert(lowerAscii(f));
        }
    }
    std::vector<std::string> out;
    for (const auto& f : files) {
        if (!shared.count(lowerAscii(f)) && !homebrewOwnsOunceSettings(f, TSNX_SD_ROOT)) {
            out.push_back(f);
        }
    }
    return out;
}

bool InstalledPorts::uninstall(const std::string& key, size_t& removed_files, std::string& out_error,
                               const UninstallProgressCallback& progress_cb,
                               const std::function<bool()>& shouldCancel) {
    removed_files = 0;
    if (shouldCancel && shouldCancel()) {
        out_error = "Uninstall cancelled";
        return false;
    }
    InstalledPort port;
    if (!load(key, port)) {
        out_error = "Port is not installed";
        return false;
    }
    UninstallStage lastStage = UninstallStage::Preparing;
    size_t lastDone = 0;
    size_t lastTotal = port.files.size();
    auto emit = [&](UninstallStage stage, size_t done, size_t total, float percent, const std::string& item) {
        lastStage = stage;
        lastDone = done;
        lastTotal = total;
        if (!progress_cb) return;
        UninstallProgress p;
        p.stage = stage;
        p.done = done;
        p.total = total;
        p.percent = std::max(0.0f, std::min(100.0f, percent));
        p.current_item = item;
        progress_cb(p);
    };

    emit(UninstallStage::Preparing, 0, port.files.size(), 1.0f, "");
    std::vector<std::string> filesToDelete = withoutFilesOfOtherPorts(key, port.files);
    if (shouldCancel && shouldCancel()) {
        out_error = "Uninstall cancelled";
        return false;
    }

    bool cancelled = false;
    removed_files = removeFilesAndEmptyDirs(
        filesToDelete,
        [&](UninstallStage stage, size_t done, size_t total, const std::string& item) {
            float pct = 85.0f;
            if (stage == UninstallStage::DeletingFiles) {
                pct = total > 0 ? (3.0f + 82.0f * (static_cast<float>(done) / static_cast<float>(total))) : 85.0f;
            } else if (stage == UninstallStage::CleaningDirs) {
                pct = total > 0 ? (85.0f + 10.0f * (static_cast<float>(done) / static_cast<float>(total))) : 95.0f;
            }
            emit(stage, done, total, pct, item);
        },
        shouldCancel,
        &cancelled);
    if (cancelled) {
        out_error = "Uninstall cancelled";
        return false;
    }
#ifdef __SWITCH__
    if (!port.forwarder_tids.empty()) {
        const size_t fwdTotal = port.forwarder_tids.size();
        emit(UninstallStage::DeletingForwarders, 0, fwdTotal, 95.0f, "");
        // ns has to be opened for the call (rc 58369 = closed service), like the library does.
        std::lock_guard<std::recursive_mutex> service_lock(g_switch_service_mutex);
        Result nsRc = nsInitialize();
        if (R_SUCCEEDED(nsRc)) {
            for (size_t i = 0; i < fwdTotal; ++i) {
                uint64_t tid = port.forwarder_tids[i];
                Result rc = nsDeleteApplicationCompletely(tid);
                util::logLine("installed_ports: delete forwarder " + std::to_string(tid) + " rc=" + std::to_string(rc));
                char tidHex[20];
                std::snprintf(tidHex, sizeof(tidHex), "%016llX", static_cast<unsigned long long>(tid));
                emit(UninstallStage::DeletingForwarders, i + 1, fwdTotal,
                     95.0f + 4.0f * (static_cast<float>(i + 1) / static_cast<float>(fwdTotal)), tidHex);
            }
            nsExit();
        } else {
            util::logLine("installed_ports: nsInitialize failed rc=" + std::to_string(nsRc));
        }
    }
#endif
    std::error_code ec;
    std::filesystem::remove(manifestPath(key), ec);
    rememberKey(key, false);
    if (!port.forwarder_tids.empty()) {
        emit(UninstallStage::DeletingForwarders, port.forwarder_tids.size(), port.forwarder_tids.size(), 100.0f, "");
    } else {
        emit(lastStage, lastDone, lastTotal, 100.0f, "");
    }
    util::logLine("installed_ports: uninstalled " + key + ", removed " + std::to_string(removed_files) + " files");
    return true;
}

} // namespace installer
