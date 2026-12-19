#include "torrent_manager.h"

#include <sys/stat.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <thread>

#include "../net/http_client.h"
#include "../utils/log.h"
#include "../utils/app_paths.h"

namespace torrent {

static bool g_logged_list_sample = false;

static bool pathExists(const std::string& path) {
    struct stat st;
    return stat(path.c_str(), &st) == 0;
}

static bool ensureDirRecursiveImpl(const std::string& path) {
    if (path.empty()) return false;
    if (pathExists(path)) return true;

    std::string cur;
    size_t pos = 0;
    if (path.rfind("sdmc:/", 0) == 0) {
        cur = "sdmc:/";
        pos = 6;
    }

    while (pos < path.size()) {
        size_t next = path.find('/', pos);
        std::string part = (next == std::string::npos) ? path.substr(pos) : path.substr(pos, next - pos);
        if (!part.empty()) {
            if (!cur.empty() && cur.back() != '/') cur += "/";
            cur += part;
            if (!pathExists(cur)) {
                TSNX_MKDIR(cur.c_str());
            }
        }
        if (next == std::string::npos) break;
        pos = next + 1;
    }
    return pathExists(path);
}

static std::string trim(const std::string& s) {
    size_t b = 0;
    while (b < s.size() && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
    size_t e = s.size();
    while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
    return s.substr(b, e - b);
}

static std::string streamRouteName(const std::string& raw_name, const std::string& fallback) {
    std::string name = trim(raw_name);
    size_t slash = name.find_last_of("/\\");
    if (slash != std::string::npos) {
        name = name.substr(slash + 1);
    }
    if (name.empty()) {
        name = fallback;
    }
    return name;
}

static bool hasExt(const std::string& name, const std::string& ext) {
    if (name.size() < ext.size()) return false;
    std::string tail = name.substr(name.size() - ext.size());
    std::string lower_tail = tail;
    std::string lower_ext = ext;
    std::transform(lower_tail.begin(), lower_tail.end(), lower_tail.begin(), [](unsigned char c){ return static_cast<char>(std::tolower(c)); });
    std::transform(lower_ext.begin(), lower_ext.end(), lower_ext.begin(), [](unsigned char c){ return static_cast<char>(std::tolower(c)); });
    return lower_tail == lower_ext;
}

static std::string normalizeRemoteId(const std::string& id) {
    std::string out = trim(id);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return out;
}

static std::string jsonEscape(const std::string& in) {
    std::string out;
    out.reserve(in.size() + 8);
    for (char c : in) {
        switch (c) {
            case '\"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default: out.push_back(c); break;
        }
    }
    return out;
}

static std::string buildUrlWithBase(const std::string& base_url, const std::string& path) {
    if (path.empty()) return base_url;
    if (path[0] == '/') return base_url + path;
    return base_url + "/" + path;
}

static std::string urlEncode(const std::string& value) {
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    out.reserve(value.size() * 3);
    for (unsigned char c : value) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            out.push_back(static_cast<char>(c));
        } else {
            out.push_back('%');
            out.push_back(hex[(c >> 4) & 0x0F]);
            out.push_back(hex[c & 0x0F]);
        }
    }
    return out;
}

static std::string normalizeBaseUrl(std::string url) {
    url = trim(url);
    if (url.empty()) return "http://127.0.0.1:8090";
    if (url.find("://") == std::string::npos) {
        url = "http://" + url;
    }
    while (!url.empty() && url.back() == '/') {
        url.pop_back();
    }
    return url;
}

static void appendUtf8Codepoint(std::string& out, uint32_t cp) {
    if (cp <= 0x7Fu) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FFu) {
        out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp <= 0xFFFFu) {
        out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp <= 0x10FFFFu) {
        out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    }
}

static bool parseHex4(const std::string& s, size_t pos, uint32_t& out) {
    if (pos + 4 > s.size()) return false;
    uint32_t val = 0;
    for (size_t i = 0; i < 4; ++i) {
        char c = s[pos + i];
        val <<= 4;
        if (c >= '0' && c <= '9') val |= static_cast<uint32_t>(c - '0');
        else if (c >= 'a' && c <= 'f') val |= static_cast<uint32_t>(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') val |= static_cast<uint32_t>(c - 'A' + 10);
        else return false;
    }
    out = val;
    return true;
}

static std::string extractBtihHash(const std::string& magnet) {
    std::string lower = magnet;
    std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    const std::string needle = "xt=urn:btih:";
    auto p = lower.find(needle);
    if (p == std::string::npos) return "";
    p += needle.size();

    auto e = lower.find('&', p);
    std::string hash = (e == std::string::npos) ? lower.substr(p) : lower.substr(p, e - p);
    if (hash.empty()) return "";
    return hash;
}

TorrentManager::TorrentManager() {
    config_dir_ = TSNX_BASE_DIR;
    download_dir_ = TSNX_DOWNLOADS_DIR;
    config_file_ = config_dir_ + "/torrserver.conf";
    torrserver_url_ = "http://127.0.0.1:8090";

    ensureDirs();
    loadConfig();

    const bool reachable = pingServer();
    server_reachable_.store(reachable);
    last_ping_at_ = std::chrono::steady_clock::now();
    if (reachable) {
        util::logLine("torrent: TorrServer API reachable at " + getServerUrl());
    } else {
        util::logLine("torrent: TorrServer API is not reachable at " + getServerUrl());
    }
}

TorrentManager::~TorrentManager() = default;

std::string TorrentManager::getServerUrl() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return torrserver_url_;
}

void TorrentManager::ensureDirs() const {
    ensureDirRecursiveImpl(config_dir_);
    ensureDirRecursiveImpl(download_dir_);
}

void TorrentManager::loadConfig() {
    std::ifstream in(config_file_);
    if (!in) return;

    std::string line;
    while (std::getline(in, line)) {
        line = trim(line);
        if (line.empty() || line[0] == '#') continue;
        auto eq = line.find('=');
        if (eq == std::string::npos) continue;

        std::string key = trim(line.substr(0, eq));
        std::string value = trim(line.substr(eq + 1));
        if (key == "torrserver_url" && !value.empty()) {
            torrserver_url_ = value;
            if (!torrserver_url_.empty() && torrserver_url_.back() == '/') {
                torrserver_url_.pop_back();
            }
        } else if (key == "download_dir" && !value.empty()) {
            download_dir_ = value;
        }
    }
}

void TorrentManager::setServerUrl(const std::string& url) {
    if (url.empty()) return;

    std::string new_url = normalizeBaseUrl(url);
    bool changed = false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (torrserver_url_ != new_url) {
            torrserver_url_ = new_url;
            changed = true;
        }
    }

    if (changed) {
        util::logLine("torrent: server URL updated to: " + new_url);
        const bool reachable = pingServerUrl(new_url);
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (torrserver_url_ == new_url) {
                server_reachable_.store(reachable);
                last_ping_at_ = std::chrono::steady_clock::now();
            }
        }
        if (reachable) {
            util::logLine("torrent: new server URL is reachable");
        } else {
            util::logLine("torrent: new server URL is not reachable");
        }
    }
}

void TorrentManager::refreshReachability() {
    std::string url;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        last_ping_at_ = std::chrono::steady_clock::time_point{};
        url = torrserver_url_;
    }
    const bool reachable = pingServerUrl(url);
    std::lock_guard<std::mutex> lock(mutex_);
    if (torrserver_url_ == url) {
        server_reachable_.store(reachable);
        last_ping_at_ = std::chrono::steady_clock::now();
    }
}

bool TorrentManager::pingServerUrl(const std::string& base_url) const {
    net::HttpClient http;
    http.setTimeout(2);
    auto echo = http.httpGet(buildUrlWithBase(base_url, "/echo"));
    if (echo.status_code == 200) return true;

    auto root = http.httpGet(buildUrlWithBase(base_url, "/"));
    if (echo.status_code == 401 || root.status_code == 401) {
        util::logLine(net::authHeaderFor(base_url).empty()
                          ? "torrent: TorrServer asks for a login (401), none is set"
                          : "torrent: TorrServer rejected the login (401)");
    }
    return root.status_code == 200;
}

bool TorrentManager::pingServer() {
    return pingServerUrl(getServerUrl());
}

bool TorrentManager::ensureReachableForRequest(const std::string& base_url, std::chrono::seconds min_retry_interval) {
    if (server_reachable_.load()) return true;
    const auto now = std::chrono::steady_clock::now();
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (server_reachable_.load()) return true;
        if (last_ping_at_.time_since_epoch().count() != 0 &&
            (now - last_ping_at_) < min_retry_interval) {
            return false;
        }
        last_ping_at_ = now;
    }
    const bool reachable = pingServerUrl(base_url);
    server_reachable_.store(reachable);
    return reachable;
}

int TorrentManager::allocateLocalId() {
    return next_local_id_++;
}

std::string TorrentManager::buildUrl(const std::string& path) const {
    return buildUrlWithBase(getServerUrl(), path);
}

static std::string extractJsonValue(const std::string& obj, const std::string& key) {
    const std::string needle = "\"" + key + "\"";
    auto kpos = obj.find(needle);
    if (kpos == std::string::npos) return "";

    auto colon = obj.find(':', kpos + needle.size());
    if (colon == std::string::npos) return "";

    size_t pos = colon + 1;
    while (pos < obj.size() && std::isspace(static_cast<unsigned char>(obj[pos]))) ++pos;
    if (pos >= obj.size() || obj[pos] != '"') return "";

    std::string value;
    for (size_t i = pos + 1; i < obj.size(); ++i) {
        char ch = obj[i];
        if (ch == '\\') {
            if (i + 1 >= obj.size()) break;
            char nxt = obj[++i];
            switch (nxt) {
                case '\"': value.push_back('\"'); break;
                case '\\': value.push_back('\\'); break;
                case '/':  value.push_back('/');  break;
                case 'b':  value.push_back('\b'); break;
                case 'f':  value.push_back('\f'); break;
                case 'n':  value.push_back('\n'); break;
                case 'r':  value.push_back('\r'); break;
                case 't':  value.push_back('\t'); break;
                case 'u': {
                    uint32_t cp = 0;
                    if (parseHex4(obj, i + 1, cp)) {
                        i += 4;
                        if (cp >= 0xD800u && cp <= 0xDBFFu &&
                            i + 6 < obj.size() && obj[i + 1] == '\\' && obj[i + 2] == 'u') {
                            uint32_t low = 0;
                            if (parseHex4(obj, i + 3, low) && low >= 0xDC00u && low <= 0xDFFFu) {
                                cp = 0x10000u + (((cp - 0xD800u) << 10) | (low - 0xDC00u));
                                i += 6;
                            }
                        }
                        appendUtf8Codepoint(value, cp);
                    } else {
                        value.push_back('u');
                    }
                    break;
                }
                default:
                    value.push_back(nxt);
                    break;
            }
            continue;
        }
        if (ch == '"') {
            return value;
        }
        value.push_back(ch);
    }
    return "";
}

static double extractJsonNumber(const std::string& obj, const std::string& key) {
    const std::string needle = "\"" + key + "\"";
    auto kpos = obj.find(needle);
    if (kpos == std::string::npos) return NAN;

    auto colon = obj.find(':', kpos + needle.size());
    if (colon == std::string::npos) return NAN;

    size_t pos = colon + 1;
    while (pos < obj.size() && std::isspace(static_cast<unsigned char>(obj[pos]))) ++pos;

    size_t end = pos;
    while (end < obj.size()) {
        char c = obj[end];
        if ((c >= '0' && c <= '9') || c == '-' || c == '+' || c == '.' || c == 'e' || c == 'E') {
            ++end;
        } else {
            break;
        }
    }

    if (end == pos) return NAN;
    return std::strtod(obj.substr(pos, end - pos).c_str(), nullptr);
}

static bool extractJsonBool(const std::string& obj, const std::string& key, bool default_value) {
    const std::string needle = "\"" + key + "\"";
    auto kpos = obj.find(needle);
    if (kpos == std::string::npos) return default_value;

    auto colon = obj.find(':', kpos + needle.size());
    if (colon == std::string::npos) return default_value;

    size_t pos = colon + 1;
    while (pos < obj.size() && std::isspace(static_cast<unsigned char>(obj[pos]))) ++pos;

    if (obj.compare(pos, 4, "true") == 0) return true;
    if (obj.compare(pos, 5, "false") == 0) return false;
    return default_value;
}

static std::vector<std::string> splitTopLevelObjects(const std::string& json) {
    std::vector<std::string> out;
    int depth = 0;
    bool in_string = false;
    bool esc = false;
    size_t start = std::string::npos;

    for (size_t i = 0; i < json.size(); ++i) {
        char c = json[i];
        if (in_string) {
            if (esc) {
                esc = false;
                continue;
            }
            if (c == '\\') {
                esc = true;
                continue;
            }
            if (c == '"') {
                in_string = false;
            }
            continue;
        }

        if (c == '"') {
            in_string = true;
            continue;
        }

        if (c == '{') {
            if (depth == 0) start = i;
            ++depth;
            continue;
        }

        if (c == '}') {
            if (depth > 0) {
                --depth;
                if (depth == 0 && start != std::string::npos) {
                    out.push_back(json.substr(start, i - start + 1));
                    start = std::string::npos;
                }
            }
        }
    }

    return out;
}

static bool tryParseAddResponseBody(const net::HttpResponse& r, std::string& out_remote_id) {
    if (r.status_code < 200 || r.status_code >= 300) return false;

    std::string id = extractJsonValue(r.body, "hash");
    if (id.empty()) id = extractJsonValue(r.body, "Hash");
    if (id.empty()) id = extractJsonValue(r.body, "id");
    if (id.empty()) id = extractJsonValue(r.body, "Id");
    if (id.empty()) {
        double n = extractJsonNumber(r.body, "id");
        if (std::isfinite(n) && n >= 0.0) id = std::to_string(static_cast<int>(n));
    }
    if (id.empty()) {
        std::string b = trim(r.body);
        if (!b.empty() && b.front() == '"' && b.back() == '"' && b.size() >= 2) {
            b = b.substr(1, b.size() - 2);
        }
        if (!b.empty()) id = b;
    }

    if (id.empty()) return false;
    out_remote_id = normalizeRemoteId(id);
    return true;
}

static bool addMagnetWithBase(const std::string& base_url,
                              const std::string& magnet,
                              std::string& out_remote_id,
                              bool& out_any_2xx) {
    out_any_2xx = false;
    net::HttpClient http;
    http.setTimeout(5);
    const std::string escaped = jsonEscape(magnet);

    auto acceptResponse = [&](const net::HttpResponse& r) -> bool {
        util::logLine("torrent: add try status=" + std::to_string(r.status_code));
        if (r.status_code >= 200 && r.status_code < 300) {
            out_any_2xx = true;
        }
        if (tryParseAddResponseBody(r, out_remote_id)) {
            util::logLine("torrent: add accepted, remote id=" + out_remote_id);
            return true;
        }
        return false;
    };

    // TorrServer vMatriX/v124+ style API (return immediately on first success).
    if (acceptResponse(http.httpPost(
            buildUrlWithBase(base_url, "/torrents"),
            std::string("{\"action\":\"add\",\"link\":\"") + escaped + "\"}"))) {
        return true;
    }

    const std::vector<std::string> json_bodies = {
        std::string("{\"link\":\"") + escaped + "\"}",
        std::string("{\"Link\":\"") + escaped + "\"}",
        std::string("{\"url\":\"") + escaped + "\"}",
        std::string("{\"Url\":\"") + escaped + "\"}",
        std::string("{\"magnet\":\"") + escaped + "\"}"
    };
    const std::string add_post_url = buildUrlWithBase(base_url, "/torrent/add");
    for (const auto& b : json_bodies) {
        if (acceptResponse(http.httpPost(add_post_url, b))) {
            return true;
        }
    }

    const std::string encoded = urlEncode(magnet);
    const std::vector<std::string> get_urls = {
        buildUrlWithBase(base_url, "/torrent/add?link=") + encoded,
        buildUrlWithBase(base_url, "/torrent/add?url=") + encoded,
        buildUrlWithBase(base_url, "/torrent/add?magnet=") + encoded
    };
    for (const auto& u : get_urls) {
        if (acceptResponse(http.httpGet(u))) {
            return true;
        }
    }

    return false;
}

static bool removeWithBase(const std::string& base_url, const std::string& remote_id) {
    net::HttpClient http;
    http.setTimeout(3);
    const std::string torrents_url = buildUrlWithBase(base_url, "/torrents");
    auto rem_res = http.httpPost(
        torrents_url,
        std::string("{\"action\":\"rem\",\"hash\":\"") + jsonEscape(remote_id) + "\"}");
    if (rem_res.status_code >= 200 && rem_res.status_code < 300) return true;

    auto drop_res = http.httpPost(
        torrents_url,
        std::string("{\"action\":\"drop\",\"hash\":\"") + jsonEscape(remote_id) + "\"}");
    if (drop_res.status_code >= 200 && drop_res.status_code < 300) return true;

    const std::string enc = urlEncode(remote_id);
    const std::vector<std::string> urls = {
        buildUrlWithBase(base_url, "/torrent/rem?hash=") + enc,
        buildUrlWithBase(base_url, "/torrent/rem?id=") + enc,
        buildUrlWithBase(base_url, "/torrent/remove?hash=") + enc,
        buildUrlWithBase(base_url, "/torrent/remove?id=") + enc
    };
    for (const auto& u : urls) {
        auto res = http.httpGet(u);
        if (res.status_code >= 200 && res.status_code < 300) {
            return true;
        }
    }
    return false;
}

static bool getDetailsWithBase(const std::string& base_url, const std::string& remote_id, std::string& out_body) {
    net::HttpClient http;
    http.setTimeout(5);
    // TorrServer modern API
    auto post = http.httpPost(
        buildUrlWithBase(base_url, "/torrents"),
        std::string("{\"action\":\"get\",\"hash\":\"") + jsonEscape(remote_id) + "\"}");
    if (post.status_code >= 200 && post.status_code < 300 && !post.body.empty()) {
        out_body = post.body;
        return true;
    }

    const std::string enc = urlEncode(remote_id);
    const std::vector<std::string> urls = {
        buildUrlWithBase(base_url, "/torrent/get?hash=") + enc,
        buildUrlWithBase(base_url, "/torrent/get?id=") + enc,
        buildUrlWithBase(base_url, "/torrent/files?hash=") + enc,
        buildUrlWithBase(base_url, "/torrent/files?id=") + enc
    };
    for (const auto& u : urls) {
        auto res = http.httpGet(u);
        if (res.status_code >= 200 && res.status_code < 300 && !res.body.empty()) {
            out_body = res.body;
            return true;
        }
    }
    return false;
}

bool TorrentManager::addMagnetViaApi(const std::string& magnet, std::string& out_remote_id) {
    const std::string base_url = getServerUrl();
    if (!ensureReachableForRequest(base_url, std::chrono::seconds(2))) {
        std::string btih = extractBtihHash(magnet);
        if (!btih.empty()) {
            out_remote_id = normalizeRemoteId(btih);
            util::logLine("torrent: add fallback using BTIH id=" + out_remote_id + " (server unreachable)");
            return true;
        }
        return false;
    }

    bool any_success_status = false;
    if (addMagnetWithBase(base_url, magnet, out_remote_id, any_success_status)) {
        server_reachable_.store(true);
        return true;
    }

    if (!any_success_status) {
        server_reachable_.store(false);
    }

    // Fallback: many APIs use BTIH hash as remote id; can work even when /add response differs.
    std::string btih = extractBtihHash(magnet);
    if (!btih.empty()) {
        out_remote_id = normalizeRemoteId(btih);
        util::logLine("torrent: add fallback using BTIH id=" + out_remote_id);
        return true;
    }

    return false;
}

bool TorrentManager::removeViaApi(const std::string& remote_id) {
    return removeWithBase(getServerUrl(), remote_id);
}

bool TorrentManager::removeTorrentByHash(const std::string& hash) {
    const std::string norm = normalizeRemoteId(hash);
    if (norm.empty()) return false;
    return removeWithBase(getServerUrl(), norm);
}

bool TorrentManager::actionViaApi(const std::string& remote_id, const std::vector<std::string>& actions) {
    const std::string base_url = getServerUrl();
    net::HttpClient http;
    for (const auto& a : actions) {
        auto by_hash = http.httpGet(buildUrlWithBase(base_url, "/torrent/") + a + "?hash=" + urlEncode(remote_id));
        if (by_hash.status_code >= 200 && by_hash.status_code < 300) return true;

        auto by_id = http.httpGet(buildUrlWithBase(base_url, "/torrent/") + a + "?id=" + urlEncode(remote_id));
        if (by_id.status_code >= 200 && by_id.status_code < 300) return true;
    }
    return false;
}

bool TorrentManager::getTorrentDetails(const std::string& remote_id, std::string& out_body) {
    const std::string base_url = getServerUrl();
    if (!ensureReachableForRequest(base_url, std::chrono::seconds(3))) {
        return false;
    }
    return getDetailsWithBase(base_url, remote_id, out_body);
}

bool TorrentManager::parseAndCacheList(const std::string& body, std::vector<TorrentInfo>& out_list) {
    if (!g_logged_list_sample && !body.empty()) {
        std::string sample = body.substr(0, body.size() > 800 ? 800 : body.size());
        util::logLine("torrent: list sample: " + sample);
        g_logged_list_sample = true;
    }

    auto objs = splitTopLevelObjects(body);
    if (objs.empty()) return false;

    out_list.clear();
    for (const auto& obj : objs) {
        std::string remote_id = extractJsonValue(obj, "hash");
        if (remote_id.empty()) remote_id = extractJsonValue(obj, "Hash");
        if (remote_id.empty()) remote_id = extractJsonValue(obj, "id");
        if (remote_id.empty()) remote_id = extractJsonValue(obj, "Id");
        if (remote_id.empty()) {
            double id_num = extractJsonNumber(obj, "id");
            if (std::isfinite(id_num) && id_num >= 0.0) {
                remote_id = std::to_string(static_cast<int>(id_num));
            }
        }
        remote_id = normalizeRemoteId(remote_id);
        if (remote_id.empty()) continue;

        int local_id = -1;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            for (const auto& it : refs_) {
                if (it.second.remote_id == remote_id) {
                    local_id = it.first;
                    break;
                }
            }
            if (local_id < 0) {
                local_id = allocateLocalId();
                refs_[local_id] = TorrentRef{local_id, remote_id};
            }
        }

        std::string name = extractJsonValue(obj, "name");
        if (name.empty()) name = extractJsonValue(obj, "Name");
        if (name.empty()) name = extractJsonValue(obj, "title");
        if (name.empty()) name = extractJsonValue(obj, "Title");

        double loaded = extractJsonNumber(obj, "loaded_size");
        double total  = extractJsonNumber(obj, "torrent_size");
        double read_useful = extractJsonNumber(obj, "bytes_read_useful_data");
        double read_data   = extractJsonNumber(obj, "bytes_read_data");
        double read_any    = extractJsonNumber(obj, "bytes_read");
        const bool has_loaded_metric =
            std::isfinite(loaded) || std::isfinite(read_useful) ||
            std::isfinite(read_data) || std::isfinite(read_any);
        double loaded_estimate = 0.0;
        if (std::isfinite(loaded) && loaded > loaded_estimate) loaded_estimate = loaded;
        if (std::isfinite(read_useful) && read_useful > loaded_estimate) loaded_estimate = read_useful;
        if (std::isfinite(read_data) && read_data > loaded_estimate) loaded_estimate = read_data;
        if (std::isfinite(read_any) && read_any > loaded_estimate) loaded_estimate = read_any;
        bool has_preloaded_fallback = false;
        if (!has_loaded_metric) {
            // TorrServer-compatible servers (e.g. FluxTorrent) may omit loaded_size/bytes_read_*
            // and report progress only via preloaded_bytes. Only use it when real loaded metrics
            // are absent so real TorrServer MatriX's preload cache buffer does not inflate progress.
            double preloaded = extractJsonNumber(obj, "preloaded_bytes");
            if (!std::isfinite(preloaded)) preloaded = extractJsonNumber(obj, "PreloadedBytes");
            if (std::isfinite(preloaded) && preloaded >= 0.0) {
                has_preloaded_fallback = true;
                if (preloaded > loaded_estimate) loaded_estimate = preloaded;
            }
        }

        double p = extractJsonNumber(obj, "progress");
        if (!std::isfinite(p)) p = extractJsonNumber(obj, "Progress");
        if (!std::isfinite(p)) p = extractJsonNumber(obj, "percent");
        if (!std::isfinite(p)) p = extractJsonNumber(obj, "Percent");
        if (!std::isfinite(p)) p = extractJsonNumber(obj, "percent_done");
        if (!std::isfinite(p)) p = extractJsonNumber(obj, "percentDone");
        if (!std::isfinite(p)) {
            if ((has_loaded_metric || has_preloaded_fallback) && std::isfinite(total) && total > 0.0) {
                // TorrServer reports loaded_size as BytesCompleted (piece-based),
                // which may stay zero for a while. Use read counters as smoother fallback.
                p = loaded_estimate / total;
            }
        }
        if (!std::isfinite(p)) p = 0.0;
        if (p > 1.0) p /= 100.0;
        if (p < 0.0) p = 0.0;
        if (p > 1.0) p = 1.0;

        double s = extractJsonNumber(obj, "download_speed_kbps");
        bool speed_is_bytes_per_sec = false;
        if (!std::isfinite(s)) s = extractJsonNumber(obj, "downloadSpeedKbps");
        if (!std::isfinite(s)) {
            s = extractJsonNumber(obj, "download_speed");
            if (std::isfinite(s)) speed_is_bytes_per_sec = true;
        }
        if (!std::isfinite(s)) {
            s = extractJsonNumber(obj, "DownloadSpeed");
            if (std::isfinite(s)) speed_is_bytes_per_sec = true;
        }
        if (!std::isfinite(s)) s = extractJsonNumber(obj, "speed");
        if (!std::isfinite(s)) s = extractJsonNumber(obj, "Speed");
        if (!std::isfinite(s) || s < 0.0) s = 0.0;
        if (speed_is_bytes_per_sec) {
            s /= 1024.0;
        } else if (s > 4096.0) {
            s /= 1024.0;
        }

        double peers_val = extractJsonNumber(obj, "active_peers");
        if (!std::isfinite(peers_val)) peers_val = extractJsonNumber(obj, "peers");
        if (!std::isfinite(peers_val)) peers_val = extractJsonNumber(obj, "ActivePeers");
        if (!std::isfinite(peers_val) || peers_val < 0.0) peers_val = 0.0;

        double seeds_val = extractJsonNumber(obj, "active_seeds");
        if (!std::isfinite(seeds_val)) seeds_val = extractJsonNumber(obj, "seeds");
        if (!std::isfinite(seeds_val)) seeds_val = extractJsonNumber(obj, "ActiveSeeds");
        if (!std::isfinite(seeds_val)) seeds_val = extractJsonNumber(obj, "connected_seeders");
        if (!std::isfinite(seeds_val) || seeds_val < 0.0) seeds_val = 0.0;

        double dht_val = extractJsonNumber(obj, "dht_nodes");
        if (!std::isfinite(dht_val)) dht_val = extractJsonNumber(obj, "dht");
        if (!std::isfinite(dht_val)) dht_val = extractJsonNumber(obj, "DhtNodes");
        if (!std::isfinite(dht_val) || dht_val < 0.0) dht_val = 0.0;

        TorrentInfo info;
        info.id = local_id;
        info.name = name;
        info.hash = remote_id;
        info.percent_done = static_cast<float>(p);
        info.download_speed_kbps = static_cast<float>(s);
        info.loaded_size = static_cast<unsigned long long>(loaded_estimate > 0.0 ? loaded_estimate : 0.0);
        info.torrent_size = static_cast<unsigned long long>((std::isfinite(total) && total > 0.0) ? total : 0.0);
        info.seeds = static_cast<int>(seeds_val);
        info.peers = static_cast<int>(peers_val);
        double known_val = extractJsonNumber(obj, "known_peers");
        if (!std::isfinite(known_val)) known_val = extractJsonNumber(obj, "total_peers");
        info.known_peers = std::isfinite(known_val) && known_val >= 0.0 ? static_cast<int>(known_val) : 0;
        info.dht = static_cast<int>(dht_val);
        out_list.push_back(info);
    }

    return !out_list.empty();
}

bool TorrentManager::resolveRemoteId(int local_id, std::string& out_remote_id) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = refs_.find(local_id);
        if (it != refs_.end() && !it->second.remote_id.empty()) {
            out_remote_id = normalizeRemoteId(it->second.remote_id);
            return true;
        }
    }

    auto list = getTorrentList();
    (void)list;

    std::lock_guard<std::mutex> lock(mutex_);
    auto it = refs_.find(local_id);
    if (it != refs_.end() && !it->second.remote_id.empty()) {
        out_remote_id = normalizeRemoteId(it->second.remote_id);
        return true;
    }

    return false;
}

int TorrentManager::addMagnet(const std::string& magnet) {
    std::string remote_id;
    if (!addMagnetViaApi(magnet, remote_id)) {
        util::logLine("torrent: error adding magnet via API");
        return -1;
    }
    remote_id = normalizeRemoteId(remote_id);

    std::lock_guard<std::mutex> lock(mutex_);
    int local_id = allocateLocalId();
    refs_[local_id] = TorrentRef{local_id, remote_id};
    return local_id;
}

std::vector<TorrentInfo> TorrentManager::getTorrentList() {
    std::vector<TorrentInfo> list;

    const std::string base_url = getServerUrl();
    if (!ensureReachableForRequest(base_url, std::chrono::seconds(5))) {
        return list;
    }

    net::HttpClient http;
    http.setTimeout(2);
    auto post = http.httpPost(buildUrlWithBase(base_url, "/torrents"), "{\"action\":\"list\"}");
    if (post.status_code >= 200 && post.status_code < 300 && !post.body.empty()) {
        if (parseAndCacheList(post.body, list)) {
            return list;
        }
    }

    std::vector<std::string> urls = {
        buildUrlWithBase(base_url, "/torrent/list"),
        buildUrlWithBase(base_url, "/torrents"),
        buildUrlWithBase(base_url, "/torrent")
    };

    for (const auto& u : urls) {
        auto res = http.httpGet(u);
        if (res.status_code < 200 || res.status_code >= 300 || res.body.empty()) {
            continue;
        }
        if (parseAndCacheList(res.body, list)) {
            return list;
        }
    }

    return list;
}

float TorrentManager::getTorrentProgress(int id) {
    auto list = getTorrentList();
    for (const auto& t : list) {
        if (t.id == id) return t.percent_done;
    }
    return 0.0f;
}

bool TorrentManager::pauseTorrent(int id) {
    std::string remote_id;
    if (!resolveRemoteId(id, remote_id)) return false;
    return actionViaApi(remote_id, {"pause", "stop"});
}

bool TorrentManager::resumeTorrent(int id) {
    std::string remote_id;
    if (!resolveRemoteId(id, remote_id)) return false;
    return actionViaApi(remote_id, {"resume", "start"});
}

bool TorrentManager::cancelTorrent(int id) {
    std::string remote_id;
    if (!resolveRemoteId(id, remote_id)) return false;
    return removeViaApi(remote_id);
}

bool TorrentManager::parseTorrentFilesJson(const std::string& body, std::vector<TorrentFileInfo>& out_files) {
    out_files.clear();
    if (body.empty()) return false;

    auto parse_file_objects = [&](const std::vector<std::string>& objs, bool require_path) -> bool {
        int fallback_index = 0;
        for (const auto& obj : objs) {
            std::string path = extractJsonValue(obj, "path");
            if (path.empty()) path = extractJsonValue(obj, "Path");

            if (require_path && path.empty()) continue;

            if (!require_path && path.empty()) {
                // Skip top-level torrent status objects before metadata is loaded.
                const bool has_status_fields =
                    !extractJsonValue(obj, "stat_string").empty() ||
                    !extractJsonValue(obj, "hash").empty() ||
                    !extractJsonValue(obj, "Hash").empty() ||
                    std::isfinite(extractJsonNumber(obj, "torrent_size"));
                if (has_status_fields) continue;
            }

            double index_n = extractJsonNumber(obj, "id");
            if (!std::isfinite(index_n)) index_n = extractJsonNumber(obj, "index");
            const bool has_explicit_index = std::isfinite(index_n);
            if (!std::isfinite(index_n)) index_n = static_cast<double>(fallback_index);

            double size_n = extractJsonNumber(obj, "length");
            if (!std::isfinite(size_n)) size_n = extractJsonNumber(obj, "size");
            if (!std::isfinite(size_n)) size_n = extractJsonNumber(obj, "Size");
            const bool has_explicit_size = std::isfinite(size_n);
            if (!std::isfinite(size_n)) size_n = 0.0;

            bool looks_like_file = !path.empty() || has_explicit_size || has_explicit_index;
            if (!looks_like_file) continue;

            std::string name = path;
            if (name.empty() && !require_path) {
                name = extractJsonValue(obj, "name");
                if (name.empty()) name = extractJsonValue(obj, "Name");
            }
            if (name.empty()) continue;

            bool wanted = extractJsonBool(obj, "wanted", true);
            wanted = extractJsonBool(obj, "Wanted", wanted);
            wanted = extractJsonBool(obj, "selected", wanted);
            wanted = extractJsonBool(obj, "Selected", wanted);

            TorrentFileInfo fi;
            fi.index = static_cast<int>(index_n);
            fi.name = name;
            fi.size = static_cast<unsigned long long>(size_n > 0.0 ? size_n : 0.0);
            fi.wanted = wanted;
            out_files.push_back(fi);
            ++fallback_index;
        }
        return !out_files.empty();
    };

    auto extract_array_for_key = [&](const std::string& payload,
                                     const std::string& key,
                                     std::string& out_array) -> bool {
        auto key_pos = payload.find(key);
        if (key_pos == std::string::npos) return false;
        auto lb = payload.find('[', key_pos + key.size());
        if (lb == std::string::npos) return false;

        size_t rb = std::string::npos;
        int depth = 0;
        bool in_string = false;
        bool esc = false;
        for (size_t i = lb; i < payload.size(); ++i) {
            char c = payload[i];
            if (in_string) {
                if (esc) {
                    esc = false;
                } else if (c == '\\') {
                    esc = true;
                } else if (c == '"') {
                    in_string = false;
                }
                continue;
            }
            if (c == '"') {
                in_string = true;
                continue;
            }
            if (c == '[') {
                ++depth;
            } else if (c == ']') {
                --depth;
                if (depth == 0) {
                    rb = i;
                    break;
                }
            }
        }

        if (rb == std::string::npos || rb <= lb) return false;
        out_array = payload.substr(lb, rb - lb + 1);
        return true;
    };

    auto parse_array_for_key = [&](const std::string& payload, const std::string& key) -> bool {
        std::string arr;
        if (!extract_array_for_key(payload, key, arr)) return false;
        auto file_objs = splitTopLevelObjects(arr);
        if (file_objs.empty()) return false;
        if (parse_file_objects(file_objs, true)) return true;
        out_files.clear();
        return false;
    };

    // Preferred formats from various TorrServer API versions.
    if (parse_array_for_key(body, "\"file_stats\"")) return true;
    if (parse_array_for_key(body, "\"Files\"")) return true;
    if (parse_array_for_key(body, "\"files\"")) return true;

    // Some APIs return JSON where file list is escaped into "data":"{...}".
    auto objs = splitTopLevelObjects(body);
    for (const auto& obj : objs) {
        std::string data = extractJsonValue(obj, "data");
        if (data.empty()) data = extractJsonValue(obj, "Data");
        if (data.empty()) continue;

        if (parse_array_for_key(data, "\"file_stats\"")) return true;
        if (parse_array_for_key(data, "\"Files\"")) return true;
        if (parse_array_for_key(data, "\"files\"")) return true;
    }

    // Last-resort fallback for endpoints that directly return file objects.
    return parse_file_objects(objs, false);
}

bool TorrentManager::getTorrentFiles(int id, std::vector<TorrentFileInfo>& out_files) {
    out_files.clear();

    std::string remote_id;
    if (!resolveRemoteId(id, remote_id)) return false;

    std::string body;
    if (!getTorrentDetails(remote_id, body)) return false;

    return parseTorrentFilesJson(body, out_files);
}

bool TorrentManager::fetchFilesFromServer(const std::string& base_url_raw,
                                          const std::string& magnet_or_hash,
                                          const std::string& known_hash,
                                          std::vector<TorrentFileInfo>& out_files,
                                          const std::atomic<bool>* cancel,
                                          const std::atomic<bool>* pause,
                                          int max_wait_sec,
                                          std::string* out_error,
                                          bool add_if_missing) {
    out_files.clear();
    if (out_error) out_error->clear();

    auto isCancelled = [&]() {
        return g_appExiting.load() || (cancel && cancel->load());
    };

    if (isCancelled()) {
        if (out_error) *out_error = "metadata fetch cancelled";
        return false;
    }

    const std::string base_url = normalizeBaseUrl(base_url_raw);
    std::string hash = normalizeRemoteId(known_hash);
    if (hash.empty() && !magnet_or_hash.empty()) {
        hash = normalizeRemoteId(extractBtihHash(magnet_or_hash));
    }

    // Fast path: torrent might already be added on TorrServer.
    if (!hash.empty()) {
        std::string body;
        if (getDetailsWithBase(base_url, hash, body) && parseTorrentFilesJson(body, out_files) && !out_files.empty()) {
            return true;
        }
    }

    if (isCancelled()) {
        if (out_error) *out_error = "metadata fetch cancelled";
        return false;
    }

    if (add_if_missing && !magnet_or_hash.empty()) {
        std::string added_id;
        bool any_2xx = false;
        const bool added = addMagnetWithBase(base_url, magnet_or_hash, added_id, any_2xx);
        if (added && !added_id.empty()) {
            hash = normalizeRemoteId(added_id);
        } else if (!any_2xx) {
            net::HttpClient http;
            http.setTimeout(2);
            auto echo = http.httpGet(buildUrlWithBase(base_url, "/echo"));
            if (echo.status_code != 200) {
                auto root = http.httpGet(buildUrlWithBase(base_url, "/"));
                if (root.status_code != 200) {
                    if (out_error) {
                        *out_error = (echo.status_code == 401 || root.status_code == 401)
                            ? "TorrServer authentication failed (401)"
                            : "TorrServer is unavailable";
                    }
                    return false;
                }
            }
        }
    }

    if (hash.empty()) {
        if (out_error) *out_error = "Failed to resolve torrent hash";
        return false;
    }

    const int wait_ms = std::max(1, max_wait_sec) * 1000;
    int active_elapsed_ms = 0;
    auto last_tick = std::chrono::steady_clock::now();

    while (!isCancelled()) {
        if (pause && pause->load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            last_tick = std::chrono::steady_clock::now();
            continue;
        }

        std::string body;
        if (getDetailsWithBase(base_url, hash, body) &&
            parseTorrentFilesJson(body, out_files) &&
            !out_files.empty()) {
            return true;
        }

        const auto now = std::chrono::steady_clock::now();
        active_elapsed_ms += static_cast<int>(
            std::chrono::duration_cast<std::chrono::milliseconds>(now - last_tick).count());
        last_tick = now;
        if (active_elapsed_ms >= wait_ms) {
            break;
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(250));
    }

    if (out_error) {
        *out_error = isCancelled() ? "metadata fetch cancelled"
                                   : "Timeout while loading torrent file list";
    }
    return false;
}

bool TorrentManager::setFileWanted(int id, int file_index, bool wanted) {
    std::string remote_id;
    if (!resolveRemoteId(id, remote_id)) return false;

    const std::string base_url = getServerUrl();
    net::HttpClient http;
    const std::string wanted_str = wanted ? "1" : "0";

    std::vector<std::string> urls = {
        buildUrlWithBase(base_url, "/torrent/set?hash=") + urlEncode(remote_id) + "&file=" + std::to_string(file_index) + "&wanted=" + wanted_str,
        buildUrlWithBase(base_url, "/torrent/set?id=") + urlEncode(remote_id) + "&file=" + std::to_string(file_index) + "&wanted=" + wanted_str,
        buildUrlWithBase(base_url, "/torrent/select?hash=") + urlEncode(remote_id) + "&file=" + std::to_string(file_index) + "&selected=" + wanted_str,
        buildUrlWithBase(base_url, "/torrent/select?id=") + urlEncode(remote_id) + "&file=" + std::to_string(file_index) + "&selected=" + wanted_str
    };

    for (const auto& u : urls) {
        auto res = http.httpGet(u);
        if (res.status_code >= 200 && res.status_code < 300) {
            return true;
        }
    }

    return false;
}

bool TorrentManager::preloadTorrentFile(int id, int file_index, const std::string& stream_name) {
    std::string remote_id;
    if (!resolveRemoteId(id, remote_id)) return false;
    if (file_index < 0) return false;

    const std::string base_url = getServerUrl();
    net::HttpClient http;
    http.setTimeout(3);

    const std::string route_name = streamRouteName(stream_name, remote_id);
    // TorrServe Android client triggers preload via /stream with short timeout.
    std::string url = buildUrlWithBase(base_url, "/stream/" + urlEncode(route_name) + "?link=") + urlEncode(remote_id) +
                      "&index=" + std::to_string(file_index) + "&preload";
    auto res = http.httpGet(url);
    util::logLine("torrent: preload request status=" + std::to_string(res.status_code) +
                  " hash=" + remote_id + " index=" + std::to_string(file_index) +
                  " route=" + route_name);

    // Timeout/error can still mean preload started on server side.
    return res.status_code == 200 || res.status_code == 206 || res.status_code == 0;
}

size_t TorrentManager::pumpStreamRead(int id, int file_index, uint64_t offset, size_t max_bytes, const std::string& stream_name) {
    std::string remote_id;
    if (!resolveRemoteId(id, remote_id)) return 0;
    if (file_index < 0 || max_bytes == 0) return 0;

    const std::string base_url = getServerUrl();
    net::HttpClient http;
    http.setTimeout(3);
    http.setKeepAlive(true);

    const std::string route_name = streamRouteName(stream_name, remote_id);
    std::string url = buildUrlWithBase(base_url, "/stream/" + urlEncode(route_name) + "?link=") + urlEncode(remote_id) +
                      "&index=" + std::to_string(file_index) + "&play";

    size_t received = 0;
    int code = http.httpGetStream(url, offset, static_cast<uint64_t>(max_bytes),
                                  [&](const void*, size_t n) -> size_t {
                                      received += n;
                                      return n;
                                  });
    if ((code == 200 || code == 206 || code == 0) && received > 0) {
        return received;
    }

    return 0;
}

bool TorrentManager::getStreamFiles(int id, std::vector<std::string>& out_paths, std::string& out_name) {
    out_paths.clear();
    out_name.clear();

    std::vector<TorrentFileInfo> files;
    if (!getTorrentFiles(id, files)) return false;

    // Keep compatibility with the existing stream installer: pick NSP/PFS0 files
    // and map them to the configured download directory.
    for (const auto& f : files) {
        if (!hasExt(f.name, ".nsp") && !hasExt(f.name, ".pfs0")) continue;

        if (out_name.empty()) out_name = f.name;

        std::string path = download_dir_;
        if (!path.empty() && path.back() != '/') path += "/";
        path += f.name;
        out_paths.push_back(path);
    }

    return !out_paths.empty();
}

} // namespace torrent

// Определение getTorrentHash вынесено сюда, после всех методов
bool torrent::TorrentManager::getTorrentHash(int id, std::string& out_hash) {
    // Сначала проверяем локальный кеш refs_
    {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = refs_.find(id);
        if (it != refs_.end() && !it->second.remote_id.empty()) {
            out_hash = it->second.remote_id;
            return true;
        }
    }

    // Пробуем обновить список и повторно проверить
    auto list = getTorrentList();
    for (const auto& t : list) {
        if (t.id == id && !t.hash.empty()) {
            out_hash = t.hash;
            return true;
        }
    }

    return false;
}
