#pragma once

#include <string>
#include <cstdint>
#include <mutex>
#include <atomic>

namespace config {

class ConfigManager {
public:
    static ConfigManager& instance();

    void load();
    void save();

    // Batches multiple setter calls into a single disk write when the outermost
    // ScopedSaveBatch leaves scope.
    class ScopedSaveBatch {
    public:
        explicit ScopedSaveBatch(ConfigManager& cfg);
        ~ScopedSaveBatch();
        ScopedSaveBatch(const ScopedSaveBatch&) = delete;
        ScopedSaveBatch& operator=(const ScopedSaveBatch&) = delete;
    private:
        ConfigManager& cfg_;
    };

    uint64_t saveCountForTest() const;

    std::string getTorrServerUrl() const;
    void setTorrServerUrl(const std::string& url);

    // Login for a TorrServer started with --httpauth; empty = none. Stored
    // as plain text in config.ini, like the rest of the settings.
    std::string getTorrServerLogin() const;
    std::string getTorrServerPassword() const;
    void setTorrServerCredentials(const std::string& login, const std::string& password);

    // The user's Telegram @username for bug reports; empty = not given.
    std::string getReportContact() const;
    void setReportContact(const std::string& contact);
    // Last tab of the "Homebrew and retro" section: "homebrew" (default) or "retro".
    std::string getHomebrewSection() const;
    void setHomebrewSection(const std::string& tab);

    static constexpr const char* DEFAULT_CATALOG_URL_RU = "https://raw.githubusercontent.com/Langegen/switch-game-collection/refs/heads/main/RU_catalog.json";
    static constexpr const char* DEFAULT_CATALOG_URL_EN = "https://raw.githubusercontent.com/Langegen/switch-game-collection/refs/heads/main/EN_catalog.json";
    static constexpr const char* DEFAULT_CATALOG_URL_ES = "https://raw.githubusercontent.com/Langegen/switch-game-collection/refs/heads/main/ES_catalog.json";
    static constexpr const char* DEFAULT_CATALOG_URL_FR = "https://raw.githubusercontent.com/Langegen/switch-game-collection/refs/heads/main/FR_catalog.json";
    static constexpr const char* DEFAULT_CATALOG_URL_DE = "https://raw.githubusercontent.com/Langegen/switch-game-collection/refs/heads/main/DE_catalog.json";
    static constexpr const char* DEFAULT_CATALOG_URL_IT = "https://raw.githubusercontent.com/Langegen/switch-game-collection/refs/heads/main/IT_catalog.json";
    static constexpr const char* DEFAULT_CATALOG_URL_PT_BR = "https://raw.githubusercontent.com/Langegen/switch-game-collection/refs/heads/main/PT_BR_catalog.json";
    static constexpr const char* DEFAULT_CATALOG_URL_ZH_HANS = "https://raw.githubusercontent.com/Langegen/switch-game-collection/refs/heads/main/ZH_Hans_catalog.json";
    static constexpr const char* DEFAULT_CATALOG_URL = DEFAULT_CATALOG_URL_RU;
    static constexpr const char* LEGACY_CATALOG_URL = "https://raw.githubusercontent.com/Langegen/switch-games/refs/heads/main/switch_games.json";

    std::string getCatalogSourceUrl() const;
    std::string getEffectiveCatalogSourceUrl() const;
    void setCatalogSourceUrl(const std::string& url);
    bool hasCustomCatalogSourceUrl() const;

    std::string getDataMode() const;
    void setDataMode(const std::string& mode);

    bool getKeepAwakeDuringDownloads() const;
    void setKeepAwakeDuringDownloads(bool enabled);

    // Screen backlight timeout in seconds during active downloads.
    // 0 = Manual (never turn off automatically), 15 = 15s, 30 = 30s, 60 = 60s, 120 = 120s.
    int getBacklightTimeout() const;
    void setBacklightTimeout(int seconds);

    // Auto-pause active downloads when battery drops to or below this percent (on battery).
    // 0 = Off (default), 10 = 10%, 15 = 15%, 20 = 20%.
    int getBatteryAutoPausePercent() const;
    void setBatteryAutoPausePercent(int percent);

    // Play a short notification chime when a download completes (default false).
    bool getDownloadCompleteSound() const;
    void setDownloadCompleteSound(bool enabled);

    // Slow downloads go to the end of the queue when another release waits and
    // the time left exceeds this many hours. 0 = off; 1, 2, 3 or 6.
    int getSlowSkipHours() const;
    void setSlowSkipHours(int hours);

    // Listen port for incoming BitTorrent connections. Forward this port on
    // the router (TCP) to the console so firewalled seeders can dial in --
    // without it, only outbound-reachable peers are usable. Default 6882.
    int getListenPort() const;
    void setListenPort(int port);

    // Prefer MSE/PE encrypted BitTorrent handshakes on outbound peer dials
    // (helps bypass ISP BitTorrent throttling; falls back to plaintext).
    bool getPreferMse() const;
    void setPreferMse(bool enabled);

    static constexpr const char* DEFAULT_CATALOG_DIFF_URL = "https://raw.githubusercontent.com/Langegen/switch-game-collection/refs/heads/main/catalog_diff.json";

    std::string getLastCatalogUpdateDate() const;
    void setLastCatalogUpdateDate(const std::string& date_yyyy_mm_dd);
    bool shouldUpdateCatalogToday() const;
    static std::string currentDateString();

    int64_t getLastCatalogDiffTime() const;
    void setLastCatalogDiffTime(int64_t timestamp);

    int64_t getLastCatalogFullTime() const;
    void setLastCatalogFullTime(int64_t timestamp);

    // App version that last downloaded the full catalog. A different value
    // at startup means the app was updated, so the catalog is re-downloaded.
    std::string getCatalogAppVersion() const;
    void setCatalogAppVersion(const std::string& version);

    bool shouldUpdateCatalogDiff() const;
    bool shouldUpdateCatalogFull() const;

    std::string getActiveCatalogLangKey() const;
    std::string getEffectiveCatalogDiffUrl() const;

    std::string getInstallLocation() const;
    void setInstallLocation(const std::string& location);

    static constexpr const char* DEFAULT_APP_UPDATE_URL = "https://api.github.com/repos/Langegen/TorrentShopNX/releases/latest";
    static constexpr const char* APP_VERSION = "2.33"; // Keep in sync with Makefile APP_VERSION

    std::string getAppUpdateUrl() const;
    std::string getEffectiveAppUpdateUrl() const;
    void setAppUpdateUrl(const std::string& url);

    bool getAutoAppUpdate() const;
    void setAutoAppUpdate(bool enabled);

    bool getCacheCoverThumbnails() const;
    void setCacheCoverThumbnails(bool enabled);

    std::string getCatalogMirrorMode() const;
    void setCatalogMirrorMode(const std::string& mode);

    std::string getLastAppUpdateCheckDate() const;
    void setLastAppUpdateCheckDate(const std::string& date_yyyy_mm_dd);
    bool shouldCheckAppUpdateToday() const;

    std::string getLastEmulatorManifestCheckDate() const;
    void setLastEmulatorManifestCheckDate(const std::string& date_yyyy_mm_dd);
    bool shouldCheckEmulatorManifestToday() const;

    std::string getLanguage() const;
    void setLanguage(const std::string& lang);

    std::string getCatalogLanguage() const;
    void setCatalogLanguage(const std::string& lang);

    // Retro Games settings
    // "auto" (default): Tico folders, Vita3K and Cemu folders; "custom": <custom path>/<console>/.
    // Older values (prompt, tico, retroarch, downloads) are read as "auto".
    std::string getRetroRomsMode() const;
    void setRetroRomsMode(const std::string& mode);
    bool isRetroCustomFolder() const;

    std::string getRetroCustomPath() const;
    void setRetroCustomPath(const std::string& path);


    // Appearance / Theme settings
    std::string getTheme() const; // "light" (default), "emerald", "cyberpunk", "ruby", "amethyst", "amber", "graphite"
    void setTheme(const std::string& theme);

    std::string getBackgroundMode() const; // "auto" (default), "emerald", "cyberpunk", "ruby", "amethyst", "amber", "custom"
    void setBackgroundMode(const std::string& mode);

    std::string getCustomBackgroundPath() const;
    void setCustomBackgroundPath(const std::string& path);

    int getBackgroundBlur() const; // 0 (Off, default), 1 (Low), 2 (Medium), 3 (High)
    void setBackgroundBlur(int level);

    int getBackgroundDim() const; // 0 (0%), 1 (15%), 2 (28% default), 3 (45%), 4 (65%)
    void setBackgroundDim(int level);

    bool getShowBottomDashboard() const; // default true
    void setShowBottomDashboard(bool enabled);

    int getFontScale() const; // 0 (100% default), 1 (115%), 2 (130%)
    void setFontScale(int level);
    float getFontScaleMultiplier() const;

    bool getSoundEffectsEnabled() const; // default true
    void setSoundEffectsEnabled(bool enabled);

    bool getRumbleEnabled() const; // default true
    void setRumbleEnabled(bool enabled);

    bool getUseBuiltinKeyboard() const; // default false
    void setUseBuiltinKeyboard(bool enabled);

private:
    ConfigManager();
    ~ConfigManager() = default;
    void syncCatalogMirrorPolicy() const;

    std::string torrserver_url_;
    std::string torrserver_login_;
    std::string torrserver_password_;
    std::string report_contact_;
    std::string homebrew_section_;
    std::string catalog_source_url_;
    std::string catalog_mirror_mode_ = "auto";
    std::string data_mode_;
    bool keep_awake_during_downloads_;
    int backlight_timeout_;
    int battery_auto_pause_percent_ = 0;
    bool download_complete_sound_ = false;
    int slow_skip_hours_ = 3;
    bool cache_cover_thumbnails_;
    int listen_port_;
    bool prefer_mse_ = false;
    std::string last_catalog_update_date_;
    int64_t last_catalog_diff_time_ = 0;
    int64_t last_catalog_full_time_ = 0;
    std::string catalog_app_version_;
    std::string install_location_;
    std::string app_update_url_;
    bool auto_app_update_;
    std::string last_app_update_check_date_;
    std::string last_emulator_manifest_check_date_;
    std::string language_;
    std::string catalog_language_;
    std::string retro_roms_mode_;
    std::string retro_custom_path_;
    std::string theme_;
    std::string background_mode_;
    std::string custom_background_path_;
    int background_blur_ = 0;
    int background_dim_ = 2;
    bool show_bottom_dashboard_ = true;
    int font_scale_ = 0;
    bool sound_effects_enabled_ = true;
    bool rumble_enabled_ = true;
    bool use_builtin_keyboard_ = false;
    std::string config_path_;
    std::string legacy_config_path_;

    // Settings are read and written from the UI thread and from worker
    // threads (catalog updater, emulator manifest check). Every accessor takes
    // this lock; getters return copies. Recursive: setters call save().
    mutable std::recursive_mutex mutex_;
    // Every Label reads the font scale on every frame: keep a lock-free copy.
    std::atomic<int> font_scale_fast_{0};
    std::mutex save_mutex_;  // one writer of config.ini at a time
    int save_batch_depth_ = 0;
    bool save_dirty_ = false;
    std::atomic<uint64_t> save_count_{0};
};

} // namespace config
