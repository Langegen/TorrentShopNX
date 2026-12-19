#include "config.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <filesystem>
#include <ctime>
#include "../utils/log.h"
#include "../utils/app_paths.h"
#include "../utils/atomic_file.h"
#include "../catalog/catalog_fallback.hpp"
#include <sstream>

#ifdef __SWITCH__
#include <switch.h>
#endif

namespace config {

static std::string normalizeCatalogUrl(std::string url) {
    if (url.empty()) return url;
    // If github.com/.../blob/..., convert to raw.githubusercontent.com/.../
    size_t ghPos = url.find("github.com/");
    if (ghPos != std::string::npos) {
        size_t blobPos = url.find("/blob/", ghPos);
        if (blobPos != std::string::npos) {
            url.replace(blobPos, 6, "/");
            ghPos = url.find("github.com/");
            if (ghPos != std::string::npos) {
                url.replace(ghPos, 10, "raw.githubusercontent.com");
            }
        }
    }
    return url;
}

namespace {

std::string trim(const std::string& in) {
    size_t b = 0;
    while (b < in.size() && std::isspace(static_cast<unsigned char>(in[b]))) ++b;
    size_t e = in.size();
    while (e > b && std::isspace(static_cast<unsigned char>(in[e - 1]))) --e;
    return in.substr(b, e - b);
}

bool parseConfigBody(const std::string& body,
                     std::string& torrserver_url,
                     std::string& catalog_source_url,
                     std::string& data_mode,
                     bool& keep_awake_during_downloads,
                     int& backlight_timeout,
                     bool& cache_cover_thumbnails,
                     int& listen_port,
                     std::string& last_catalog_update_date,
                     int64_t& last_catalog_diff_time,
                     int64_t& last_catalog_full_time,
                     std::string& install_location,
                     std::string& app_update_url,
                     bool& auto_app_update,
                     std::string& last_app_update_check_date,
                     std::string& last_emulator_manifest_check_date,
                     std::string& language,
                     std::string& retro_roms_mode,
                     std::string& retro_custom_path,
                     std::string& theme,
                     std::string& background_mode,
                     std::string& custom_background_path,
                     int& background_blur,
                     int& background_dim,
                     bool& show_bottom_dashboard,
                     int& font_scale,
                     bool& sound_effects_enabled,
                     bool& rumble_enabled,
                     bool& use_builtin_keyboard,
                     std::string& catalog_app_version) {
    bool parsed_known_keys = false;
    std::string legacy_single_value;

    auto parseBool = [](std::string value, bool default_value) {
        std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) {
            return static_cast<char>(std::tolower(c));
        });
        if (value == "1" || value == "true" || value == "yes" || value == "on") return true;
        if (value == "0" || value == "false" || value == "no" || value == "off") return false;
        return default_value;
    };

    size_t pos = 0;
    while (pos < body.size()) {
        size_t end = body.find('\n', pos);
        std::string line = (end == std::string::npos) ? body.substr(pos) : body.substr(pos, end - pos);
        line = trim(line);
        if (!line.empty() && line[0] != '#' && line[0] != ';' && line[0] != '[') {
            size_t eq = line.find('=');
            if (eq != std::string::npos) {
                std::string key = trim(line.substr(0, eq));
                std::string val = trim(line.substr(eq + 1));
                if (key == "torrserver_url") {
                    torrserver_url = val;
                    parsed_known_keys = true;
                } else if (key == "catalog_source_url") {
                    catalog_source_url = val;
                    parsed_known_keys = true;
                } else if (key == "data_mode") {
                    data_mode = val;
                    parsed_known_keys = true;
                } else if (key == "keep_awake_during_downloads") {
                    keep_awake_during_downloads = parseBool(val, keep_awake_during_downloads);
                    parsed_known_keys = true;
                } else if (key == "backlight_timeout") {
                    int t = std::atoi(val.c_str());
                    if (t == 15 || t == 30 || t == 60 || t == 120) backlight_timeout = t;
                    else backlight_timeout = 0;
                    parsed_known_keys = true;
                } else if (key == "cache_cover_thumbnails") {
                    cache_cover_thumbnails = parseBool(val, cache_cover_thumbnails);
                    parsed_known_keys = true;
                } else if (key == "listen_port") {
                    int p = std::atoi(val.c_str());
                    if (p > 0 && p < 65536) listen_port = p;
                    parsed_known_keys = true;
                } else if (key == "last_catalog_update_date") {
                    last_catalog_update_date = val;
                    parsed_known_keys = true;
                } else if (key == "last_catalog_diff_time") {
                    try { last_catalog_diff_time = std::stoll(val); } catch (...) {}
                    parsed_known_keys = true;
                } else if (key == "last_catalog_full_time") {
                    try { last_catalog_full_time = std::stoll(val); } catch (...) {}
                    parsed_known_keys = true;
                } else if (key == "install_location") {
                    install_location = val;
                    parsed_known_keys = true;
                } else if (key == "app_update_url") {
                    app_update_url = val;
                    parsed_known_keys = true;
                } else if (key == "auto_app_update") {
                    auto_app_update = parseBool(val, auto_app_update);
                    parsed_known_keys = true;
                } else if (key == "last_app_update_check_date") {
                    last_app_update_check_date = val;
                    parsed_known_keys = true;
                } else if (key == "last_emulator_manifest_check_date") {
                    last_emulator_manifest_check_date = val;
                    parsed_known_keys = true;
                } else if (key == "language") {
                    language = val;
                    parsed_known_keys = true;
                } else if (key == "retro_roms_mode") {
                    retro_roms_mode = val;
                    parsed_known_keys = true;
                } else if (key == "retro_custom_path") {
                    retro_custom_path = val;
                    parsed_known_keys = true;
                } else if (key == "theme") {
                    theme = val;
                    parsed_known_keys = true;
                } else if (key == "background_mode") {
                    background_mode = val;
                    parsed_known_keys = true;
                } else if (key == "custom_background_path") {
                    custom_background_path = val;
                    parsed_known_keys = true;
                } else if (key == "background_blur") {
                    try { background_blur = std::stoi(val); } catch (...) {}
                    parsed_known_keys = true;
                } else if (key == "background_dim") {
                    try { background_dim = std::stoi(val); } catch (...) {}
                    parsed_known_keys = true;
                } else if (key == "show_bottom_dashboard") {
                    show_bottom_dashboard = parseBool(val, show_bottom_dashboard);
                    parsed_known_keys = true;
                } else if (key == "font_scale") {
                    try { font_scale = std::stoi(val); } catch (...) {}
                    parsed_known_keys = true;
                } else if (key == "sound_effects") {
                    sound_effects_enabled = parseBool(val, sound_effects_enabled);
                    parsed_known_keys = true;
                } else if (key == "joycon_rumble") {
                    rumble_enabled = parseBool(val, rumble_enabled);
                    parsed_known_keys = true;
                } else if (key == "use_builtin_keyboard") {
                    use_builtin_keyboard = parseBool(val, use_builtin_keyboard);
                    parsed_known_keys = true;
                } else if (key == "catalog_app_version") {
                    catalog_app_version = val;
                    parsed_known_keys = true;
                }
            } else if (legacy_single_value.empty()) {
                // Legacy format: config.txt contained only TorrServer URL in one line.
                legacy_single_value = line;
            }
        }
        if (end == std::string::npos) break;
        pos = end + 1;
    }

    if (!parsed_known_keys && !legacy_single_value.empty()) {
        torrserver_url = legacy_single_value;
        parsed_known_keys = true;
    }
    return parsed_known_keys;
}

int normalizeSlowSkipHours(int hours) {
    return (hours == 0 || hours == 1 || hours == 2 || hours == 3 || hours == 6) ? hours : 3;
}

int normalizeBatteryAutoPausePercent(int percent) {
    return (percent == 10 || percent == 15 || percent == 20) ? percent : 0;
}

// Value of `key=...` in the config body; `out` is left alone when the key is
// missing. Only the leading spaces of the value are dropped, so a password
// may end with a space.
void readRawKey(const std::string& body, const std::string& key, std::string& out) {
    size_t pos = 0;
    while (pos < body.size()) {
        size_t end = body.find('\n', pos);
        std::string line = (end == std::string::npos) ? body.substr(pos) : body.substr(pos, end - pos);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        size_t eq = line.find('=');
        if (eq != std::string::npos && trim(line.substr(0, eq)) == key) {
            size_t v = eq + 1;
            while (v < line.size() && (line[v] == ' ' || line[v] == '\t')) ++v;
            out = line.substr(v);
            return;
        }
        if (end == std::string::npos) break;
        pos = end + 1;
    }
}

bool readWholeFile(const std::string& path, std::string& out) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in.is_open()) return false;
    std::streamsize size = in.tellg();
    if (size < 0) return false;
    in.seekg(0, std::ios::beg);
    out.resize(static_cast<size_t>(size));
    if (size > 0) {
        in.read(&out[0], size);
        if (!in && in.gcount() != size) {
            out.resize(static_cast<size_t>(in.gcount()));
        }
    }
    return true;
}

bool isValidLanguage(const std::string& lang) {
    return lang == "auto" ||
           lang == "ru" ||
           lang == "en-US" || lang == "en" ||
           lang == "es" ||
           lang == "fr" ||
           lang == "de" ||
           lang == "it" ||
           lang == "pt-BR" || lang == "pt" ||
           lang == "zh-Hans" || lang == "zh-CN" || lang == "zh-Hant" || lang == "zh" ||
           lang == "ja" ||
           lang == "ar" || lang == "hu" || lang == "vi" ||
           lang == "ua" || lang == "uk";
}

std::string normalizeCatalogLanguage(const std::string& lang) {
    if (lang.empty() || lang == "auto") return "auto";
    if (lang == "ru") return "ru";
    if (lang == "en" || lang == "en-US") return "en";
    if (lang == "es") return "es";
    if (lang == "fr") return "fr";
    if (lang == "de") return "de";
    if (lang == "it") return "it";
    if (lang == "pt-BR" || lang == "pt" || lang == "pt_br") return "pt-BR";
    if (lang == "zh-Hans" || lang == "zh-CN" || lang == "zh_hans" || lang == "zh") return "zh-Hans";
    return "auto";
}

bool isDefaultCatalogUrl(const std::string& url) {
    return url.empty() ||
           url == ConfigManager::DEFAULT_CATALOG_URL_RU ||
           url == ConfigManager::DEFAULT_CATALOG_URL_EN ||
           url == ConfigManager::DEFAULT_CATALOG_URL_ES ||
           url == ConfigManager::DEFAULT_CATALOG_URL_FR ||
           url == ConfigManager::DEFAULT_CATALOG_URL_DE ||
           url == ConfigManager::DEFAULT_CATALOG_URL_IT ||
           url == ConfigManager::DEFAULT_CATALOG_URL_PT_BR ||
           url == ConfigManager::DEFAULT_CATALOG_URL_ZH_HANS ||
           url == ConfigManager::LEGACY_CATALOG_URL ||
           url.rfind("https://raw.githubusercontent.com/Langegen/switch-game-collection/", 0) == 0 ||
           url.rfind("https://github.com/Langegen/switch-game-collection/", 0) == 0 ||
           url.rfind("https://raw.githubusercontent.com/Langegen/switch-games/", 0) == 0 ||
           url.rfind("https://github.com/Langegen/switch-games/", 0) == 0;
}

} // namespace

ConfigManager& ConfigManager::instance() {
    static ConfigManager* inst = new ConfigManager();
    return *inst;
}

ConfigManager::ConfigManager() {
#ifdef __SWITCH__
    config_path_ = "sdmc:/switch/TorrentShopNX/config.ini";
    legacy_config_path_ = "sdmc:/switch/TorrentShopNX/config.txt";
#else
    config_path_ = "config.ini";
    legacy_config_path_ = "config.txt";
#endif
    // PC tests override the path with an env var (the sdmc: path is unusable
    // outside the console).
    if (const char* p = std::getenv("TSNX_CONFIG_PATH")) {
        if (p[0]) config_path_ = p;
    }
    torrserver_url_ = "http://192.168.1.100:8090";
    catalog_source_url_.clear();
    data_mode_ = "local_client";
    keep_awake_during_downloads_ = true;
    backlight_timeout_ = 0;
    cache_cover_thumbnails_ = true;
    catalog_mirror_mode_ = "auto";
    listen_port_ = 6882;
    last_catalog_update_date_.clear();
    install_location_ = "auto";
    app_update_url_ = "https://api.github.com/repos/Langegen/TorrentShopNX/releases/latest";
    auto_app_update_ = true;
    last_app_update_check_date_.clear();
    last_emulator_manifest_check_date_.clear();
    language_ = "auto";
    catalog_language_ = "auto";
    retro_roms_mode_ = "auto";
    retro_custom_path_.clear();
    theme_ = "light";
    background_mode_ = "auto";
    custom_background_path_.clear();
    show_bottom_dashboard_ = true;
    font_scale_ = 0;
    use_builtin_keyboard_ = false;
    load();
    syncCatalogMirrorPolicy();
    font_scale_fast_.store(font_scale_, std::memory_order_relaxed);
}

void ConfigManager::load() {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    std::string body;
    if (readWholeFile(util::existingOrBackup(config_path_), body)) {
        parseConfigBody(body, torrserver_url_, catalog_source_url_, data_mode_,
                        keep_awake_during_downloads_, backlight_timeout_, cache_cover_thumbnails_, listen_port_,
                        last_catalog_update_date_, last_catalog_diff_time_, last_catalog_full_time_,
                        install_location_, app_update_url_,
                        auto_app_update_, last_app_update_check_date_, last_emulator_manifest_check_date_, language_,
                        retro_roms_mode_, retro_custom_path_,
                        theme_, background_mode_, custom_background_path_,
                        background_blur_, background_dim_,
                        show_bottom_dashboard_, font_scale_,
                        sound_effects_enabled_, rumble_enabled_,
                        use_builtin_keyboard_,
                        catalog_app_version_);
        readRawKey(body, "torrserver_login", torrserver_login_);
        readRawKey(body, "torrserver_password", torrserver_password_);
        readRawKey(body, "report_contact", report_contact_);
        readRawKey(body, "homebrew_section", homebrew_section_);
        readRawKey(body, "catalog_language", catalog_language_);
        catalog_language_ = normalizeCatalogLanguage(catalog_language_);
        readRawKey(body, "catalog_mirror_mode", catalog_mirror_mode_);
        if (catalog_mirror_mode_ != "auto" && catalog_mirror_mode_ != "github" &&
            catalog_mirror_mode_ != "jsdelivr" && catalog_mirror_mode_ != "gitlab") {
            catalog_mirror_mode_ = "auto";
        }
        {
            std::string raw;
            readRawKey(body, "slow_skip_hours", raw);
            if (!raw.empty()) slow_skip_hours_ = normalizeSlowSkipHours(std::atoi(raw.c_str()));
        }
        {
            std::string raw;
            readRawKey(body, "battery_auto_pause_percent", raw);
            if (!raw.empty()) battery_auto_pause_percent_ = normalizeBatteryAutoPausePercent(std::atoi(raw.c_str()));
        }
        {
            std::string raw;
            readRawKey(body, "download_complete_sound", raw);
            if (!raw.empty()) {
                std::string low = raw;
                std::transform(low.begin(), low.end(), low.begin(), [](unsigned char c) {
                    return static_cast<char>(std::tolower(c));
                });
                download_complete_sound_ = (low == "1" || low == "true" || low == "yes" || low == "on");
            }
        }
        {
            std::string raw;
            readRawKey(body, "prefer_mse", raw);
            if (!raw.empty()) {
                std::string low = raw;
                std::transform(low.begin(), low.end(), low.begin(), [](unsigned char c) {
                    return static_cast<char>(std::tolower(c));
                });
                prefer_mse_ = (low == "1" || low == "true" || low == "yes" || low == "on");
            }
        }
        if (data_mode_ != "torrserver" && data_mode_ != "local_client") data_mode_ = "local_client";
        if (install_location_ != "sd" && install_location_ != "nand" && install_location_ != "usb") install_location_ = "auto";
        if (!isValidLanguage(language_)) language_ = "auto";
        if (retro_roms_mode_ != "custom") {
            retro_roms_mode_ = "auto";
        }
        if (theme_ != "emerald" && theme_ != "cyberpunk" && theme_ != "ruby" && theme_ != "amethyst" && theme_ != "amber" && theme_ != "light" && theme_ != "graphite") {
            theme_ = "light";
        }
        if (background_mode_ != "auto" && background_mode_ != "emerald" && background_mode_ != "cyberpunk" &&
            background_mode_ != "ruby" && background_mode_ != "amethyst" && background_mode_ != "amber" &&
            background_mode_ != "light" && background_mode_ != "graphite" && background_mode_ != "custom") {
            background_mode_ = "auto";
        }
        if (background_blur_ < 0 || background_blur_ > 3) background_blur_ = 0;
        if (background_dim_ < 0 || background_dim_ > 4) background_dim_ = 2;
        if (font_scale_ < 0 || font_scale_ > 2) font_scale_ = 0;
        util::logLine("config: loaded config.ini, TorrServer URL: " + torrserver_url_ +
                      (torrserver_login_.empty() ? "" : " (with login)") + ", theme: " + theme_ +
                      ", background_mode: " + background_mode_);
        return;
    }

    // Backward compatibility: migrate old config.txt on first run.
    if (readWholeFile(legacy_config_path_, body)) {
        parseConfigBody(body, torrserver_url_, catalog_source_url_, data_mode_,
                        keep_awake_during_downloads_, backlight_timeout_, cache_cover_thumbnails_, listen_port_,
                        last_catalog_update_date_, last_catalog_diff_time_, last_catalog_full_time_,
                        install_location_, app_update_url_,
                        auto_app_update_, last_app_update_check_date_, last_emulator_manifest_check_date_, language_,
                        retro_roms_mode_, retro_custom_path_,
                        theme_, background_mode_, custom_background_path_,
                        background_blur_, background_dim_,
                        show_bottom_dashboard_, font_scale_,
                        sound_effects_enabled_, rumble_enabled_,
                        use_builtin_keyboard_,
                        catalog_app_version_);
        if (data_mode_ != "torrserver" && data_mode_ != "local_client") data_mode_ = "local_client";
        if (install_location_ != "sd" && install_location_ != "nand" && install_location_ != "usb") install_location_ = "auto";
        if (!isValidLanguage(language_)) language_ = "auto";
        if (retro_roms_mode_ != "custom") {
            retro_roms_mode_ = "auto";
        }
        if (theme_ != "emerald" && theme_ != "cyberpunk" && theme_ != "ruby" && theme_ != "amethyst" && theme_ != "amber" && theme_ != "light" && theme_ != "graphite") {
            theme_ = "light";
        }
        if (background_mode_ != "auto" && background_mode_ != "emerald" && background_mode_ != "cyberpunk" &&
            background_mode_ != "ruby" && background_mode_ != "amethyst" && background_mode_ != "amber" &&
            background_mode_ != "light" && background_mode_ != "graphite" && background_mode_ != "custom") {
            background_mode_ = "auto";
        }
        if (background_blur_ < 0 || background_blur_ > 3) background_blur_ = 0;
        if (background_dim_ < 0 || background_dim_ > 4) background_dim_ = 2;
        if (font_scale_ < 0 || font_scale_ > 2) font_scale_ = 0;
        util::logLine("config: loaded legacy config.txt, migrating to config.ini");
        save();
        return;
    }

    util::logLine("config: config files not found, using defaults");
    save();
}

ConfigManager::ScopedSaveBatch::ScopedSaveBatch(ConfigManager& cfg) : cfg_(cfg) {
    std::lock_guard<std::recursive_mutex> lock(cfg_.mutex_);
    cfg_.save_batch_depth_++;
}

ConfigManager::ScopedSaveBatch::~ScopedSaveBatch() {
    bool flushNow = false;
    {
        std::lock_guard<std::recursive_mutex> lock(cfg_.mutex_);
        if (cfg_.save_batch_depth_ > 0) cfg_.save_batch_depth_--;
        if (cfg_.save_batch_depth_ == 0 && cfg_.save_dirty_) {
            cfg_.save_dirty_ = false;
            flushNow = true;
        }
    }
    if (flushNow) {
        cfg_.save();
    }
}

uint64_t ConfigManager::saveCountForTest() const {
    return save_count_.load(std::memory_order_relaxed);
}

void ConfigManager::save() {
    {
        std::lock_guard<std::recursive_mutex> lock(mutex_);
        if (save_batch_depth_ > 0) {
            save_dirty_ = true;
            return;
        }
    }
    try {
        std::filesystem::path dir = "sdmc:/switch/TorrentShopNX";
        if (config_path_.rfind("sdmc:/", 0) == 0 && !std::filesystem::exists(dir)) {
            std::filesystem::create_directories(dir);
        }
    } catch (...) {
        // PC builds have no sdmc: drive; nothing to create, saving is best-effort.
    }

    std::ostringstream out;
    std::string path;
    {
        std::lock_guard<std::recursive_mutex> lock(mutex_);
        path = config_path_;
        out << "[general]\n";
        out << "torrserver_url=" << torrserver_url_ << "\n";
        out << "torrserver_login=" << torrserver_login_ << "\n";
        out << "torrserver_password=" << torrserver_password_ << "\n";
        out << "catalog_source_url=" << catalog_source_url_ << "\n";
        out << "catalog_mirror_mode=" << catalog_mirror_mode_ << "\n";
        out << "data_mode=" << data_mode_ << "\n";
        out << "keep_awake_during_downloads=" << (keep_awake_during_downloads_ ? "true" : "false") << "\n";
        out << "backlight_timeout=" << backlight_timeout_ << "\n";
        out << "battery_auto_pause_percent=" << battery_auto_pause_percent_ << "\n";
        out << "download_complete_sound=" << (download_complete_sound_ ? "true" : "false") << "\n";
        out << "cache_cover_thumbnails=" << (cache_cover_thumbnails_ ? "true" : "false") << "\n";
        out << "listen_port=" << listen_port_ << "\n";
        out << "prefer_mse=" << (prefer_mse_ ? "true" : "false") << "\n";
        out << "slow_skip_hours=" << slow_skip_hours_ << "\n";
        out << "last_catalog_update_date=" << last_catalog_update_date_ << "\n";
        out << "last_catalog_diff_time=" << last_catalog_diff_time_ << "\n";
        out << "last_catalog_full_time=" << last_catalog_full_time_ << "\n";
        out << "catalog_app_version=" << catalog_app_version_ << "\n";
        out << "install_location=" << install_location_ << "\n";
        out << "app_update_url=" << app_update_url_ << "\n";
        out << "auto_app_update=" << (auto_app_update_ ? "true" : "false") << "\n";
        out << "last_app_update_check_date=" << last_app_update_check_date_ << "\n";
        out << "last_emulator_manifest_check_date=" << last_emulator_manifest_check_date_ << "\n";
        out << "language=" << language_ << "\n";
        out << "catalog_language=" << catalog_language_ << "\n";
        out << "retro_roms_mode=" << retro_roms_mode_ << "\n";
        out << "retro_custom_path=" << retro_custom_path_ << "\n";
        out << "theme=" << theme_ << "\n";
        out << "background_mode=" << background_mode_ << "\n";
        out << "custom_background_path=" << custom_background_path_ << "\n";
        out << "background_blur=" << background_blur_ << "\n";
        out << "background_dim=" << background_dim_ << "\n";
        out << "show_bottom_dashboard=" << (show_bottom_dashboard_ ? "true" : "false") << "\n";
        out << "font_scale=" << font_scale_ << "\n";
        out << "sound_effects=" << (sound_effects_enabled_ ? "true" : "false") << "\n";
        out << "joycon_rumble=" << (rumble_enabled_ ? "true" : "false") << "\n";
        out << "use_builtin_keyboard=" << (use_builtin_keyboard_ ? "true" : "false") << "\n";
        out << "report_contact=" << report_contact_ << "\n";
        if (!homebrew_section_.empty()) out << "homebrew_section=" << homebrew_section_ << "\n";
    }

    // Write a temp file and rename it into place: a crash or power loss in the
    // middle of a save used to leave an empty config.ini.
    std::lock_guard<std::mutex> saveLock(save_mutex_);
    std::string err;
    if (!util::atomicWriteFile(path, out.str(), &err)) {
        util::logLine("config: failed to save config.ini: " + err);
        return;
    }
#ifdef __SWITCH__
    fsdevCommitDevice("sdmc");
#endif
    save_count_.fetch_add(1, std::memory_order_relaxed);
    util::logLine("config: saved config.ini");
}

std::string ConfigManager::getTorrServerUrl() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    return torrserver_url_;
}

void ConfigManager::setTorrServerUrl(const std::string& url) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    torrserver_url_ = url;
    save();
}

std::string ConfigManager::getTorrServerLogin() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    return torrserver_login_;
}

std::string ConfigManager::getTorrServerPassword() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    return torrserver_password_;
}

void ConfigManager::setTorrServerCredentials(const std::string& login, const std::string& password) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    torrserver_login_ = login;
    torrserver_password_ = login.empty() ? std::string() : password;
    save();
}

std::string ConfigManager::getReportContact() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    return report_contact_;
}

void ConfigManager::setReportContact(const std::string& contact) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (report_contact_ != contact) {
        report_contact_ = contact;
        save();
    }
}

std::string ConfigManager::getHomebrewSection() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (homebrew_section_ == "pc") return "pc";
    if (homebrew_section_ == "homebrew") return "homebrew";
    return "retro";
}

void ConfigManager::setHomebrewSection(const std::string& tab) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    std::string v = "retro";
    if (tab == "pc") v = "pc";
    else if (tab == "homebrew") v = "homebrew";
    if (homebrew_section_ != v) {
        homebrew_section_ = v;
        save();
    }
}

std::string ConfigManager::getCatalogSourceUrl() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    return catalog_source_url_;
}

std::string ConfigManager::getEffectiveCatalogSourceUrl() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    std::string url = normalizeCatalogUrl(catalog_source_url_);

    if (!isDefaultCatalogUrl(url)) {
        return url;
    }

    // Determine default catalog based on catalog_language_ (or active / configured UI language if "auto")
    std::string lang = (!catalog_language_.empty() && catalog_language_ != "auto")
                           ? catalog_language_
                           : language_;
    if (lang.empty() || lang == "auto") {
#ifdef __SWITCH__
        uint64_t languageCode = 0;
        if (R_SUCCEEDED(setGetSystemLanguage(&languageCode))) {
            char* languageName = (char*)&languageCode;
            lang = std::string(languageName);
        } else {
            lang = "en-US";
        }
#else
        lang = "ru";
#endif
    }

    if (lang == "ru" || lang.rfind("ru", 0) == 0 ||
        lang == "ua" || lang.rfind("ua", 0) == 0 ||
        lang == "uk" || lang.rfind("uk", 0) == 0) {
        return DEFAULT_CATALOG_URL_RU;
    } else if (lang == "es" || lang.rfind("es", 0) == 0) {
        return DEFAULT_CATALOG_URL_ES;
    } else if (lang == "fr" || lang.rfind("fr", 0) == 0) {
        return DEFAULT_CATALOG_URL_FR;
    } else if (lang == "de" || lang.rfind("de", 0) == 0) {
        return DEFAULT_CATALOG_URL_DE;
    } else if (lang == "it" || lang.rfind("it", 0) == 0) {
        return DEFAULT_CATALOG_URL_IT;
    } else if (lang == "pt-BR" || lang.rfind("pt", 0) == 0) {
        return DEFAULT_CATALOG_URL_PT_BR;
    } else if (lang == "zh-Hans" || lang.rfind("zh", 0) == 0) {
        return DEFAULT_CATALOG_URL_ZH_HANS;
    } else if (lang == "ar" || lang.rfind("ar", 0) == 0) {
        return DEFAULT_CATALOG_URL_EN;
    }

    return DEFAULT_CATALOG_URL_EN;
}

void ConfigManager::setCatalogSourceUrl(const std::string& url) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    catalog_source_url_ = normalizeCatalogUrl(url);
    save();
}

bool ConfigManager::hasCustomCatalogSourceUrl() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    return !isDefaultCatalogUrl(normalizeCatalogUrl(catalog_source_url_));
}

std::string ConfigManager::getDataMode() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    return data_mode_;
}

void ConfigManager::setDataMode(const std::string& mode) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    std::string normalized = mode;
    std::transform(normalized.begin(), normalized.end(), normalized.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    if (normalized != "torrserver" && normalized != "local_client") {
        normalized = "local_client";
    }
    data_mode_ = normalized;
    save();
}

bool ConfigManager::getKeepAwakeDuringDownloads() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    return keep_awake_during_downloads_;
}

void ConfigManager::setKeepAwakeDuringDownloads(bool enabled) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    keep_awake_during_downloads_ = enabled;
    save();
}

int ConfigManager::getBacklightTimeout() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    return backlight_timeout_;
}

int ConfigManager::getSlowSkipHours() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    return slow_skip_hours_;
}

void ConfigManager::setSlowSkipHours(int hours) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    slow_skip_hours_ = normalizeSlowSkipHours(hours);
    save();
}

void ConfigManager::setBacklightTimeout(int seconds) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (seconds != 15 && seconds != 30 && seconds != 60 && seconds != 120) {
        backlight_timeout_ = 0;
    } else {
        backlight_timeout_ = seconds;
    }
    save();
}

int ConfigManager::getListenPort() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    return listen_port_;
}

void ConfigManager::setListenPort(int port) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (port <= 0 || port >= 65536) return;
    listen_port_ = port;
    save();
}

bool ConfigManager::getPreferMse() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    return prefer_mse_;
}

void ConfigManager::setPreferMse(bool enabled) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    prefer_mse_ = enabled;
    save();
}

std::string ConfigManager::getLastCatalogUpdateDate() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    return last_catalog_update_date_;
}

void ConfigManager::setLastCatalogUpdateDate(const std::string& date_yyyy_mm_dd) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    last_catalog_update_date_ = date_yyyy_mm_dd;
    save();
}

std::string ConfigManager::currentDateString() {
    std::time_t now = std::time(nullptr);
    if (now <= 0) return "";

    std::tm tm_now = {};
#if defined(_MSC_VER) || defined(__MINGW32__)
    localtime_s(&tm_now, &now);
#else
    localtime_r(&now, &tm_now);
#endif
    char buf[16] = {0};
    if (std::strftime(buf, sizeof(buf), "%Y-%m-%d", &tm_now) == 0) {
        return "";
    }
    return std::string(buf);
}

bool ConfigManager::shouldUpdateCatalogToday() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    const std::string today = currentDateString();
    if (today.empty()) return false;
    return last_catalog_update_date_ != today;
}

int64_t ConfigManager::getLastCatalogDiffTime() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    return last_catalog_diff_time_;
}

void ConfigManager::setLastCatalogDiffTime(int64_t timestamp) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    last_catalog_diff_time_ = timestamp;
    save();
}

int64_t ConfigManager::getLastCatalogFullTime() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    return last_catalog_full_time_;
}

void ConfigManager::setLastCatalogFullTime(int64_t timestamp) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    last_catalog_full_time_ = timestamp;
    save();
}

std::string ConfigManager::getCatalogAppVersion() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    return catalog_app_version_;
}

void ConfigManager::setCatalogAppVersion(const std::string& version) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    catalog_app_version_ = version;
    save();
}

bool ConfigManager::shouldUpdateCatalogDiff() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    std::time_t now = std::time(nullptr);
    if (now <= 0) return false;
    if (last_catalog_diff_time_ <= 0) return true;
    return (now - last_catalog_diff_time_) >= (4 * 3600); // 4 hours
}

bool ConfigManager::shouldUpdateCatalogFull() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    std::time_t now = std::time(nullptr);
    if (now <= 0) return false;
    if (last_catalog_full_time_ <= 0) return true;
    return (now - last_catalog_full_time_) >= (48 * 3600); // 48 hours (2 days)
}

std::string ConfigManager::getActiveCatalogLangKey() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    std::string effUrl = getEffectiveCatalogSourceUrl();
    if (effUrl.find("EN_catalog") != std::string::npos) return "en";
    if (effUrl.find("ES_catalog") != std::string::npos) return "es";
    if (effUrl.find("FR_catalog") != std::string::npos) return "fr";
    if (effUrl.find("DE_catalog") != std::string::npos) return "de";
    if (effUrl.find("IT_catalog") != std::string::npos) return "it";
    if (effUrl.find("PT_BR_catalog") != std::string::npos) return "pt_br";
    if (effUrl.find("ZH_Hans_catalog") != std::string::npos) return "zh_hans";
    return "ru";
}

std::string ConfigManager::getEffectiveCatalogDiffUrl() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    std::string url = normalizeCatalogUrl(catalog_source_url_);
    if (isDefaultCatalogUrl(url)) {
        return DEFAULT_CATALOG_DIFF_URL;
    }

    size_t lastSlash = url.find_last_of('/');
    if (lastSlash != std::string::npos) {
        return url.substr(0, lastSlash + 1) + "catalog_diff.json";
    }
    return DEFAULT_CATALOG_DIFF_URL;
}

std::string ConfigManager::getInstallLocation() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    return install_location_;
}

void ConfigManager::setInstallLocation(const std::string& location) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    install_location_ = location;
    save();
}

std::string ConfigManager::getAppUpdateUrl() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    return app_update_url_;
}

std::string ConfigManager::getEffectiveAppUpdateUrl() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (app_update_url_.empty()) {
        return DEFAULT_APP_UPDATE_URL;
    }
    return app_update_url_;
}

void ConfigManager::setAppUpdateUrl(const std::string& url) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    app_update_url_ = url;
    save();
}

bool ConfigManager::getAutoAppUpdate() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    return auto_app_update_;
}

void ConfigManager::setAutoAppUpdate(bool enabled) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    auto_app_update_ = enabled;
    save();
}

bool ConfigManager::getCacheCoverThumbnails() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    return cache_cover_thumbnails_;
}

void ConfigManager::setCacheCoverThumbnails(bool enabled) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    cache_cover_thumbnails_ = enabled;
    save();
}

void ConfigManager::syncCatalogMirrorPolicy() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    catalog::setMirrorPreference(catalog::parseMirrorPreference(catalog_mirror_mode_));
    const bool isZhUi = (language_.rfind("zh", 0) == 0);
    const bool isZhCat = (catalog_language_.rfind("zh", 0) == 0) ||
                         (getActiveCatalogLangKey() == "zh_hans");
    catalog::setPreferChinaMirrors(isZhUi || isZhCat);
}

std::string ConfigManager::getCatalogMirrorMode() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    return catalog_mirror_mode_;
}

void ConfigManager::setCatalogMirrorMode(const std::string& mode) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (mode != "auto" && mode != "github" && mode != "jsdelivr" && mode != "gitlab") {
        catalog_mirror_mode_ = "auto";
    } else {
        catalog_mirror_mode_ = mode;
    }
    catalog::resetMirrorSessionState();
    syncCatalogMirrorPolicy();
    save();
}

std::string ConfigManager::getLastAppUpdateCheckDate() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    return last_app_update_check_date_;
}

void ConfigManager::setLastAppUpdateCheckDate(const std::string& date_yyyy_mm_dd) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    last_app_update_check_date_ = date_yyyy_mm_dd;
    save();
}

bool ConfigManager::shouldCheckAppUpdateToday() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    const std::string today = currentDateString();
    if (today.empty()) return false;
    return last_app_update_check_date_ != today;
}

std::string ConfigManager::getLastEmulatorManifestCheckDate() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    return last_emulator_manifest_check_date_;
}

void ConfigManager::setLastEmulatorManifestCheckDate(const std::string& date_yyyy_mm_dd) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    last_emulator_manifest_check_date_ = date_yyyy_mm_dd;
    save();
}

bool ConfigManager::shouldCheckEmulatorManifestToday() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    const std::string today = currentDateString();
    if (today.empty()) return false;
    return last_emulator_manifest_check_date_ != today;
}

std::string ConfigManager::getLanguage() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    return language_;
}

void ConfigManager::setLanguage(const std::string& lang) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (!isValidLanguage(lang)) {
        language_ = "auto";
    } else {
        language_ = lang;
    }
    syncCatalogMirrorPolicy();
    save();
}

std::string ConfigManager::getCatalogLanguage() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    return catalog_language_;
}

void ConfigManager::setCatalogLanguage(const std::string& lang) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    catalog_language_ = normalizeCatalogLanguage(lang);
    syncCatalogMirrorPolicy();
    save();
}

std::string ConfigManager::getRetroRomsMode() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    return retro_roms_mode_;
}

void ConfigManager::setRetroRomsMode(const std::string& mode) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (mode == "auto" || mode == "custom") {
        retro_roms_mode_ = mode;
        save();
    }
}

bool ConfigManager::isRetroCustomFolder() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    return retro_roms_mode_ == "custom";
}

std::string ConfigManager::getRetroCustomPath() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    return retro_custom_path_;
}

void ConfigManager::setRetroCustomPath(const std::string& path) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    retro_custom_path_ = path;
    save();
}



std::string ConfigManager::getTheme() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    return theme_;
}

void ConfigManager::setTheme(const std::string& theme) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (!theme.empty()) {
        theme_ = theme;
        save();
    }
}

std::string ConfigManager::getBackgroundMode() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    return background_mode_;
}

void ConfigManager::setBackgroundMode(const std::string& mode) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    background_mode_ = mode;
    save();
}

std::string ConfigManager::getCustomBackgroundPath() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    return custom_background_path_;
}

void ConfigManager::setCustomBackgroundPath(const std::string& path) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    custom_background_path_ = path;
    save();
}

int ConfigManager::getBackgroundBlur() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    return background_blur_;
}

void ConfigManager::setBackgroundBlur(int level) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (level < 0) level = 0;
    if (level > 3) level = 3;
    background_blur_ = level;
    save();
}

int ConfigManager::getBackgroundDim() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    return background_dim_;
}

void ConfigManager::setBackgroundDim(int level) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (level < 0) level = 0;
    if (level > 4) level = 4;
    background_dim_ = level;
    save();
}

bool ConfigManager::getShowBottomDashboard() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    return show_bottom_dashboard_;
}

void ConfigManager::setShowBottomDashboard(bool enabled) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    show_bottom_dashboard_ = enabled;
    save();
}

int ConfigManager::getFontScale() const {
    return font_scale_fast_.load(std::memory_order_relaxed);
}

void ConfigManager::setFontScale(int level) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (level < 0) level = 0;
    if (level > 2) level = 2;
    font_scale_ = level;
    font_scale_fast_.store(level, std::memory_order_relaxed);
    save();
}

float ConfigManager::getFontScaleMultiplier() const {
    switch (font_scale_fast_.load(std::memory_order_relaxed)) {
        case 1: return 1.15f;
        case 2: return 1.30f;
        default: return 1.0f;
    }
}

bool ConfigManager::getSoundEffectsEnabled() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    return sound_effects_enabled_;
}

void ConfigManager::setSoundEffectsEnabled(bool enabled) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (sound_effects_enabled_ != enabled) {
        sound_effects_enabled_ = enabled;
        save();
    }
}

bool ConfigManager::getRumbleEnabled() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    return rumble_enabled_;
}

void ConfigManager::setRumbleEnabled(bool enabled) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (rumble_enabled_ != enabled) {
        rumble_enabled_ = enabled;
        save();
    }
}

bool ConfigManager::getUseBuiltinKeyboard() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    return use_builtin_keyboard_;
}

void ConfigManager::setUseBuiltinKeyboard(bool enabled) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (use_builtin_keyboard_ != enabled) {
        use_builtin_keyboard_ = enabled;
        save();
    }
}

int ConfigManager::getBatteryAutoPausePercent() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    return battery_auto_pause_percent_;
}

void ConfigManager::setBatteryAutoPausePercent(int percent) {
    int normalized = normalizeBatteryAutoPausePercent(percent);
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (battery_auto_pause_percent_ != normalized) {
        battery_auto_pause_percent_ = normalized;
        save();
    }
}

bool ConfigManager::getDownloadCompleteSound() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    return download_complete_sound_;
}

void ConfigManager::setDownloadCompleteSound(bool enabled) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (download_complete_sound_ != enabled) {
        download_complete_sound_ = enabled;
        save();
    }
}

} // namespace config
