#pragma once

#include <cstdint>
#include <string>
#include <cstdio>

namespace util {

struct SdkVersion {
    uint8_t major = 0;
    uint8_t minor = 0;
    uint8_t micro = 0;
    uint8_t rel = 0;
    bool valid = false;

    std::string toString() const {
        if (!valid) return "";
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%u.%u.%u", major, minor, micro);
        return std::string(buf);
    }

    bool empty() const {
        return !valid || (major == 0 && minor == 0 && micro == 0);
    }

    bool operator>(const SdkVersion& o) const {
        if (!valid || !o.valid) return false;
        if (major != o.major) return major > o.major;
        if (minor != o.minor) return minor > o.minor;
        return micro > o.micro;
    }

    bool operator<(const SdkVersion& o) const {
        if (!valid || !o.valid) return false;
        if (major != o.major) return major < o.major;
        if (minor != o.minor) return minor < o.minor;
        return micro < o.micro;
    }

    bool operator>=(const SdkVersion& o) const {
        return !(*this < o);
    }

    bool operator<=(const SdkVersion& o) const {
        return !(*this > o);
    }

    bool operator==(const SdkVersion& o) const {
        return valid && o.valid && major == o.major && minor == o.minor && micro == o.micro;
    }

    static SdkVersion parse(uint32_t val) {
        SdkVersion v;
        if (val == 0) return v;
        uint8_t b3 = (val >> 24) & 0xFF;
        uint8_t b2 = (val >> 16) & 0xFF;
        uint8_t b1 = (val >> 8) & 0xFF;
        uint8_t b0 = val & 0xFF;
        if (b3 > 0) {
            v.major = b3;
            v.minor = b2;
            v.micro = b1;
            v.rel = b0;
        } else {
            // Pre-launch or small SDK format: 0.b2.b1
            v.major = b3;
            v.minor = b2;
            v.micro = b1;
            v.rel = b0;
        }
        v.valid = true;
        return v;
    }

    static SdkVersion parseString(const std::string& str) {
        SdkVersion v;
        if (str.empty()) return v;
        int maj = 0, min = 0, mic = 0;
        if (std::sscanf(str.c_str(), "%d.%d.%d", &maj, &min, &mic) >= 2) {
            v.major = static_cast<uint8_t>(maj);
            v.minor = static_cast<uint8_t>(min);
            v.micro = static_cast<uint8_t>(mic);
            v.valid = true;
        }
        return v;
    }
};

// Returns console firmware / SDK version (e.g. 18.1.0).
SdkVersion getConsoleSdkVersion();

// Returns true if free space was successfully queried.
// storageId: 1 for SD card, 0 for NAND (built-in user storage), 2 for external USB.
// On non-Switch platforms, returns simulated values.
bool getStorageFreeSpace(int storageId, int64_t& out_free_space);

// Returns both free and total space of a storage (SD, NAND or USB).
// storageId: 1 for SD card, 0 for NAND (built-in user storage), 2 for external USB.
// On non-Switch platforms, returns simulated values.
bool getStorageStats(int storageId, int64_t& out_free_space, int64_t& out_total_space);

// Nexus USB / External HDD helper functions
bool isNexusUsbSupported();
bool isNexusUsbConnected();
bool getUsbStorageStats(int64_t& out_free_space, int64_t& out_total_space);
bool getUsbStorageFreeSpace(int64_t& out_free_space);

// 4 GiB - 1 byte: max single file size supported by FAT32
constexpr uint64_t kFat32MaxFileSize = 0xFFFFFFFFULL;

// Returns true if the SD card filesystem is FAT32 (imposing a 4GB file size limit).
// Returns false on exFAT (and PC host platforms unless TSNX_FAKE_FAT32=1 is set).
bool isSdCardFat32();

// Refcounted sleep inhibitor: disables auto-sleep (appletSetAutoSleepDisabled)
// and asserts media playback keep-awake (appletSetMediaPlaybackState) so the
// console screen does not dim or enter sleep during long background work.
// Works in both Title mode and Applet mode, safe and idempotent.
void preventSleepBegin();
void preventSleepEnd();

// Unconditional CPU boost (used at cold startup): raises the CPU from 1020 MHz
// to 1785 MHz (ApmCpuBoostMode_FastLoad) and disables auto-sleep. Note that
// Horizon OS underclocks GPU to 76.8 MHz while FastLoad is active.
void cpuBoostBegin();
void cpuBoostEnd();

// Background transfer boost: always prevents auto-sleep immediately, and enables
// ApmCpuBoostMode_FastLoad only while the UI is idle or screen backlight is OFF
// (controlled via setUiIdleForCpuBoost) so active UI navigation stays at 60 FPS.
void backgroundBoostBegin();
void backgroundBoostEnd();
void setUiIdleForCpuBoost(bool idle);

// RAII helper to ensure auto-sleep is disabled during a critical scope.
struct ScopedSleepInhibitor {
    ScopedSleepInhibitor() { preventSleepBegin(); }
    ~ScopedSleepInhibitor() { preventSleepEnd(); }
    ScopedSleepInhibitor(const ScopedSleepInhibitor&) = delete;
    ScopedSleepInhibitor& operator=(const ScopedSleepInhibitor&) = delete;
};

// RAII helper to ensure unconditional CPU boost and sleep prevention.
struct ScopedCpuBoost {
    ScopedCpuBoost() { cpuBoostBegin(); }
    ~ScopedCpuBoost() { cpuBoostEnd(); }
    ScopedCpuBoost(const ScopedCpuBoost&) = delete;
    ScopedCpuBoost& operator=(const ScopedCpuBoost&) = delete;
};

// RAII helper to ensure sleep prevention + idle-gated CPU boost during heavy ops.
struct ScopedBackgroundCpuBoost {
    ScopedBackgroundCpuBoost() { backgroundBoostBegin(); }
    ~ScopedBackgroundCpuBoost() { backgroundBoostEnd(); }
    ScopedBackgroundCpuBoost(const ScopedBackgroundCpuBoost&) = delete;
    ScopedBackgroundCpuBoost& operator=(const ScopedBackgroundCpuBoost&) = delete;
};

// Joy-Con / controller haptic feedback.
// style = 1: subtle navigation tick
// style = 2: button press / click
// style = 3: strong notification / favorite toggle
void triggerHapticFeedback(int style = 1);
void shutdownHaptic();

// Screen backlight control (OLED/LCD display power saving & burn-in protection).
// off = true: turn screen backlight off (black screen).
// off = false: turn screen backlight back on.
// Safe, idempotent, and a no-op on non-Switch platforms.
void setBacklightOff(bool off);
bool isBacklightOff();

// Thread-safe cached battery percentage and charger status.
// Returns true if battery info is available; on desktop returns true only when
// TSNX_FAKE_BATTERY is set (for testing), otherwise false.
bool getBatteryStatus(int& out_percent, bool& out_charging);

// Safely unmount RomFS and update tracking state
void unmountRomfs();

// Parses compression ratio for NSZ from image_format string (e.g. ".NSZ (сжато ~46%, установленный объём 0.67 ГБ)")
// or returns 1.30 as fallback.
double parseNszCompressionRatio(const std::string& image_format, uint64_t total_torrent_bytes = 0);

// Returns true if tid has valid format and magnitude of a Nintendo Switch title ID
inline bool isSwitchTitleId(uint64_t tid) {
    return tid >= 0x0001000000000000ULL;
}

// Robustly parses a 16-character hexadecimal Title ID from a file name or path.
// Supports [...] and (...) delimiters, standalone names, and protects against false positives
// such as "[Complete Edition]".
uint64_t parseTitleIdFromFileName(const std::string& name);

// Parses integer version from filename (e.g. "[v3276800]", "(v65536)", "[v0]"). Returns 0 if absent/v0.
uint32_t parseVersionFromFileName(const std::string& name);

// What of a game is on the console (SD card, system memory or game card).
struct InstalledGameInfo {
    bool installed = false;      // base game or its update is present
    uint32_t patchVersion = 0;   // installed update (N << 16), 0 = none
    std::string displayVersion;  // version from the game's NACP ("1.0.3"), "" if unknown
    std::string sdkVersion;      // SDK version from library scan or NCA header ("18.1.0"), "" if unknown
};

// Looks up one game by its application id (title id & ~0x1FFF).
// Blocking ns/ncm IPC: call from a worker thread, not the UI thread.
// Off-Switch, TSNX_FAKE_INSTALLED lists installed games for testing:
// "010059C002AC2000=1.0.2@131072,01007EF00011E000" (version, then the
// installed update number after '@').
InstalledGameInfo queryInstalledGame(uint64_t appId);

} // namespace util

