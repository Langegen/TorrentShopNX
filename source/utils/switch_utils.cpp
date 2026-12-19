#include "switch_utils.h"
#include "app_paths.h"
#include "log.h"
#include "../config/config.h"
#include "../installer/nexus_usb_client.h"
#include "nacp_text.h"
#include <borealis/extern/nlohmann/json.hpp>
#include <fstream>
#include <cstdlib>
#include <memory>
#include <string>
#include <chrono>
#include <cctype>
#include <algorithm>
#include <cmath>

#ifdef __SWITCH__
#include <borealis.hpp>
#include <switch.h>
#include <atomic>
#include <mutex>
#include <condition_variable>
#include <array>
#include "../engine/thread_cfg.h"
extern std::recursive_mutex g_switch_service_mutex;
#endif

namespace util {

#ifdef __SWITCH__
namespace {
std::atomic<int> g_sleep_inhibit_count{0};
std::mutex g_boost_mtx;
int g_forced_boost_count = 0;
int g_bg_boost_count = 0;
bool g_ui_idle_for_boost = false;
bool g_fast_load_active = false;

bool boostAllowed() {
    AppletType type = appletGetAppletType();
    if (type == AppletType_LibraryApplet || type == AppletType_OverlayApplet)
        return false;   // no apm privileges / no point in applet mode
    return hosversionAtLeast(7, 0, 0);   // ApmCpuBoostMode needs 7.0.0+
}

// Caller holds g_boost_mtx. Formats a message to log after unlocking.
void applyCpuBoostLocked(std::string& logMsg) {
    const bool wantFast = boostAllowed() &&
                          ((g_forced_boost_count > 0) || (g_bg_boost_count > 0 && g_ui_idle_for_boost));
    if (wantFast == g_fast_load_active) {
        return;
    }
    Result rc = appletSetCpuBoostMode(wantFast ? ApmCpuBoostMode_FastLoad : ApmCpuBoostMode_Normal);
    if (R_SUCCEEDED(rc)) {
        g_fast_load_active = wantFast;
        logMsg = wantFast ? "switch_utils: CPU boost enabled (1785 MHz)"
                          : "switch_utils: CPU boost released";
    } else if (wantFast) {
        logMsg = "switch_utils: CPU boost failed rc=" + std::to_string(rc);
    } else {
        g_fast_load_active = false;
        logMsg = "switch_utils: CPU boost release failed rc=" + std::to_string(rc);
    }
}

struct SpaceCache {
    std::chrono::steady_clock::time_point last_query;
    s64 free_space = 0;
    s64 total_space = 0;
    bool valid = false;
};
SpaceCache g_space_cache[3]; // 0: NAND (BuiltInUser), 1: SD (SdCard), 2: USB (NexusUsb)
// Guards g_space_cache only. A cache hit must not wait for
// g_switch_service_mutex, which the installer and library hold across slow
// ns/ncm work.
std::mutex g_space_cache_mtx;
} // namespace

void preventSleepBegin() {
    int c = g_sleep_inhibit_count.fetch_add(1);
    if (c == 0) {
        if (hosversionAtLeast(5, 0, 0)) {
            appletSetAutoSleepDisabled(true);
        }
        appletSetMediaPlaybackState(true);
        util::logLine("switch_utils: sleep inhibited (auto-sleep disabled & keep-awake active)");
    }
}

void preventSleepEnd() {
    int c = g_sleep_inhibit_count.fetch_sub(1);
    if (c <= 1) {
        g_sleep_inhibit_count.store(0);
        if (hosversionAtLeast(5, 0, 0)) {
            appletSetAutoSleepDisabled(false);
        }
        appletSetMediaPlaybackState(false);
        util::logLine("switch_utils: sleep inhibition released");
    }
}

void cpuBoostBegin() {
    preventSleepBegin();
    if (!boostAllowed()) return;
    std::string logMsg;
    {
        std::lock_guard<std::mutex> lock(g_boost_mtx);
        g_forced_boost_count++;
        applyCpuBoostLocked(logMsg);
    }
    if (!logMsg.empty()) util::logLine(logMsg);
}

void cpuBoostEnd() {
    if (boostAllowed()) {
        std::string logMsg;
        {
            std::lock_guard<std::mutex> lock(g_boost_mtx);
            if (g_forced_boost_count > 0) g_forced_boost_count--;
            applyCpuBoostLocked(logMsg);
        }
        if (!logMsg.empty()) util::logLine(logMsg);
    }
    preventSleepEnd();
}

void backgroundBoostBegin() {
    preventSleepBegin();
    if (!boostAllowed()) return;
    std::string logMsg;
    {
        std::lock_guard<std::mutex> lock(g_boost_mtx);
        g_bg_boost_count++;
        applyCpuBoostLocked(logMsg);
    }
    if (!logMsg.empty()) util::logLine(logMsg);
}

void backgroundBoostEnd() {
    if (boostAllowed()) {
        std::string logMsg;
        {
            std::lock_guard<std::mutex> lock(g_boost_mtx);
            if (g_bg_boost_count > 0) g_bg_boost_count--;
            applyCpuBoostLocked(logMsg);
        }
        if (!logMsg.empty()) util::logLine(logMsg);
    }
    preventSleepEnd();
}

void setUiIdleForCpuBoost(bool idle) {
    if (!boostAllowed()) return;
    std::string logMsg;
    {
        std::lock_guard<std::mutex> lock(g_boost_mtx);
        if (g_ui_idle_for_boost == idle) return;
        g_ui_idle_for_boost = idle;
        applyCpuBoostLocked(logMsg);
    }
    if (!logMsg.empty()) util::logLine(logMsg);
}

namespace {
std::atomic<bool> g_backlight_off{false};
} // namespace

void setBacklightOff(bool off) {
    if (!hosversionAtLeast(4, 0, 0)) return;
    if (g_backlight_off.load() == off) return;
    
    Result rc = appletSetLcdBacklightOffEnabled(off);
    if (R_SUCCEEDED(rc)) {
        g_backlight_off.store(off);
        util::logLine(std::string("switch_utils: screen backlight ") + (off ? "turned OFF" : "turned ON"));
    } else {
        util::logLine("switch_utils: appletSetLcdBacklightOffEnabled(" + std::to_string(off) + ") failed rc=" + std::to_string(rc));
    }
}

bool isBacklightOff() {
    return g_backlight_off.load();
}
#else
void preventSleepBegin() {}
void preventSleepEnd() {}
void cpuBoostBegin() {}
void cpuBoostEnd() {}
void backgroundBoostBegin() {}
void backgroundBoostEnd() {}
void setUiIdleForCpuBoost(bool) {}

namespace {
bool g_mock_backlight_off = false;
} // namespace

void setBacklightOff(bool off) {
    if (g_mock_backlight_off != off) {
        g_mock_backlight_off = off;
        util::logLine(std::string("switch_utils (mock): screen backlight ") + (off ? "OFF" : "ON"));
    }
}

bool isBacklightOff() {
    return g_mock_backlight_off;
}
#endif

bool getBatteryStatus(int& out_percent, bool& out_charging) {
#ifdef __SWITCH__
    struct BatteryCache {
        std::chrono::steady_clock::time_point last_query{};
        int percent = 100;
        bool charging = true;
        bool valid = false;
    };
    static BatteryCache s_cache;
    static std::mutex s_cache_mtx;

    const auto now = std::chrono::steady_clock::now();
    {
        std::lock_guard<std::mutex> lock(s_cache_mtx);
        if (s_cache.valid &&
            std::chrono::duration_cast<std::chrono::seconds>(now - s_cache.last_query).count() < 5) {
            out_percent = s_cache.percent;
            out_charging = s_cache.charging;
            return true;
        }
    }

    u32 charge = 0;
    PsmChargerType type = PsmChargerType_Unconnected;
    Result rc1 = psmGetBatteryChargePercentage(&charge);
    Result rc2 = psmGetChargerType(&type);
    if (R_FAILED(rc1) || R_FAILED(rc2)) {
        return false;
    }

    int pct = static_cast<int>(charge);
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    bool chg = (type == PsmChargerType_EnoughPower || type == PsmChargerType_LowPower);

    {
        std::lock_guard<std::mutex> lock(s_cache_mtx);
        s_cache.percent = pct;
        s_cache.charging = chg;
        s_cache.last_query = std::chrono::steady_clock::now();
        s_cache.valid = true;
    }
    out_percent = pct;
    out_charging = chg;
    return true;
#else
    const char* fakePct = std::getenv("TSNX_FAKE_BATTERY");
    if (!fakePct || !fakePct[0]) {
        return false;
    }
    int pct = std::atoi(fakePct);
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    const char* fakeChg = std::getenv("TSNX_FAKE_CHARGING");
    bool chg = (fakeChg && (std::string(fakeChg) == "1" || std::string(fakeChg) == "true"));
    out_percent = pct;
    out_charging = chg;
    return true;
#endif
}

#ifdef __SWITCH__
namespace {
static HidVibrationDeviceHandle s_vibe_handles[6] = {};
static bool s_vibe_initialized = false;
static std::mutex s_vibe_mutex;

static void ensureVibrationInit() {
    if (s_vibe_initialized) return;
    std::lock_guard<std::mutex> lock(s_vibe_mutex);
    if (s_vibe_initialized) return;

    // 0, 1: Handheld Joy-Cons (attached)
    hidInitializeVibrationDevices(&s_vibe_handles[0], 2, HidNpadIdType_Handheld, HidNpadStyleTag_NpadHandheld);
    // 2, 3: Player 1 Joy-Con pair (detached wireless)
    hidInitializeVibrationDevices(&s_vibe_handles[2], 2, HidNpadIdType_No1, HidNpadStyleTag_NpadJoyDual);
    // 4, 5: Player 1 Pro Controller
    hidInitializeVibrationDevices(&s_vibe_handles[4], 2, HidNpadIdType_No1, HidNpadStyleTag_NpadFullKey);

    s_vibe_initialized = true;
}

// Sends one vibration value to every connected player-1 controller (HID IPC).
static void sendVibrationValue(const HidVibrationValue& val) {
    ensureVibrationInit();

    std::array<HidVibrationDeviceHandle, 4> active_handles{};
    std::array<HidVibrationValue, 4> active_vals{};
    int count = 0;

    u32 handheld_style = hidGetNpadStyleSet(HidNpadIdType_Handheld);
    if (handheld_style & HidNpadStyleTag_NpadHandheld) {
        active_handles[count] = s_vibe_handles[0];
        active_vals[count++]  = val;
        active_handles[count] = s_vibe_handles[1];
        active_vals[count++]  = val;
    }

    u32 p1_style = hidGetNpadStyleSet(HidNpadIdType_No1);
    if (p1_style & HidNpadStyleTag_NpadJoyDual) {
        if (count < 4) {
            active_handles[count] = s_vibe_handles[2];
            active_vals[count++]  = val;
        }
        if (count < 4) {
            active_handles[count] = s_vibe_handles[3];
            active_vals[count++]  = val;
        }
    } else if (p1_style & HidNpadStyleTag_NpadFullKey) {
        if (count < 4) {
            active_handles[count] = s_vibe_handles[4];
            active_vals[count++]  = val;
        }
        if (count < 4) {
            active_handles[count] = s_vibe_handles[5];
            active_vals[count++]  = val;
        }
    }

    if (count == 0) {
        // Fallback: send to handheld handles
        active_handles[0] = s_vibe_handles[0];
        active_handles[1] = s_vibe_handles[1];
        active_vals[0]    = val;
        active_vals[1]    = val;
        count = 2;
    }

    hidSendVibrationValues(active_handles.data(), active_vals.data(), count);
}

// Haptic pulses run on their own thread: the HID calls (and the wait before
// the stop value) never hold up the UI thread on a focus change.
struct HapticPulse {
    HidVibrationValue value;
    long duration_ms;
};

std::mutex s_haptic_mutex;
std::condition_variable s_haptic_cv;
HapticPulse s_haptic_pending{};
Thread s_haptic_thread{};
bool s_haptic_has_pending = false;
bool s_haptic_thread_started = false;
bool s_haptic_thread_ok = false;
bool s_haptic_stopping = false;

static void hapticThreadMain() {
    const HidVibrationValue zero_val = {0.0f, 160.0f, 0.0f, 320.0f};
    std::unique_lock<std::mutex> lock(s_haptic_mutex);
    while (!s_haptic_stopping && !g_appExiting.load()) {
        s_haptic_cv.wait_for(lock, std::chrono::milliseconds(500), [] {
            return s_haptic_has_pending || s_haptic_stopping || g_appExiting.load();
        });
        if (s_haptic_stopping || g_appExiting.load()) break;
        if (!s_haptic_has_pending) continue;

        HapticPulse pulse = s_haptic_pending;
        s_haptic_has_pending = false;

        lock.unlock();
        sendVibrationValue(pulse.value);
        lock.lock();

        // Hold the pulse; a newer one replaces it without a stop in between
        s_haptic_cv.wait_for(lock, std::chrono::milliseconds(pulse.duration_ms), [] {
            return s_haptic_has_pending || s_haptic_stopping || g_appExiting.load();
        });
        if (s_haptic_stopping || g_appExiting.load()) break;
        if (s_haptic_has_pending) continue;

        lock.unlock();
        sendVibrationValue(zero_val);
        lock.lock();
    }
}

static void sendNativeVibration(float amp_low, float freq_low, float amp_high, float freq_high, long duration_ms) {
    if (g_appExiting.load()) return;

    std::lock_guard<std::mutex> lock(s_haptic_mutex);
    if (s_haptic_stopping || g_appExiting.load()) return;
    if (!s_haptic_thread_started) {
        // A native libnx thread, not std::thread: std::thread::detach() can
        // throw here, and the joinable temporary then calls std::terminate.
        s_haptic_thread_started = true;   // one attempt only
        if (R_FAILED(threadCreate(&s_haptic_thread, [](void*) { hapticThreadMain(); }, nullptr, nullptr, 0x4000,
                                  TSNX_THREAD_ARGS(TSNX_CORE_WORK, 0x2C)))) {
            s_haptic_thread_ok = false;
            util::logLine("switch_utils: haptic thread create failed, rumble disabled");
            return;
        }
        if (R_FAILED(threadStart(&s_haptic_thread))) {
            threadClose(&s_haptic_thread);
            s_haptic_thread_ok = false;
            util::logLine("switch_utils: haptic thread start failed, rumble disabled");
            return;
        }
        s_haptic_thread_ok = true;
    }
    if (!s_haptic_thread_ok) return;   // no thread: skip haptics, never block the UI
    s_haptic_pending.value.amp_low   = amp_low;
    s_haptic_pending.value.freq_low  = freq_low;
    s_haptic_pending.value.amp_high  = amp_high;
    s_haptic_pending.value.freq_high = freq_high;
    s_haptic_pending.duration_ms     = duration_ms;
    s_haptic_has_pending = true;
    s_haptic_cv.notify_one();
}
} // namespace
#endif

void shutdownHaptic() {
#ifdef __SWITCH__
    bool should_join = false;
    {
        std::lock_guard<std::mutex> lock(s_haptic_mutex);
        s_haptic_stopping = true;
        s_haptic_has_pending = false;
        should_join = s_haptic_thread_ok;
        s_haptic_thread_ok = false;
    }
    s_haptic_cv.notify_all();
    if (should_join) {
        threadWaitForExit(&s_haptic_thread);
        threadClose(&s_haptic_thread);
        util::logLine("switch_utils: haptic thread stopped");
    }
#endif
}

void triggerHapticFeedback(int style) {
#ifdef __SWITCH__
    if (!config::ConfigManager::instance().getRumbleEnabled()) return;

    static auto s_last_nav_haptic = std::chrono::steady_clock::time_point{};
    if (style == 1) { // subtle tick (navigation focus change)
        auto now = std::chrono::steady_clock::now();
        if (std::chrono::duration_cast<std::chrono::milliseconds>(now - s_last_nav_haptic).count() < 40) {
            return;
        }
        s_last_nav_haptic = now;
        // Subtle, gentle, high-frequency tick (3.5% amplitude, 320 Hz, 12 ms, zero low-motor rumble)
        sendNativeVibration(0.0f, 160.0f, 0.035f, 320.0f, 12);
    } else if (style == 2) { // click / select / open
        // Crisp tactile click
        sendNativeVibration(0.025f, 160.0f, 0.075f, 320.0f, 20);
    } else if (style == 3) { // success / favorite
        // Pleasant confirmation pulse
        sendNativeVibration(0.05f, 160.0f, 0.12f, 320.0f, 35);
    }
#endif
}

bool getStorageStats(int storageId, int64_t& out_free_space, int64_t& out_total_space) {
#ifdef __SWITCH__
    int cache_idx = 0;
    if (storageId == 1) cache_idx = 1;
    else if (storageId == 2) cache_idx = 2;

    const auto now = std::chrono::steady_clock::now();
    {
        std::lock_guard<std::mutex> cache_lock(g_space_cache_mtx);
        if (g_space_cache[cache_idx].valid &&
            std::chrono::duration_cast<std::chrono::milliseconds>(now - g_space_cache[cache_idx].last_query).count() < 5000) {
            out_free_space = g_space_cache[cache_idx].free_space;
            out_total_space = g_space_cache[cache_idx].total_space;
            return true;
        }
    }
#endif

    if (storageId == 2) {
#ifdef __SWITCH__
        uint64_t free_b = 0, total_b = 0;
        if (installer::NexusUsbClient::instance().getSpace(0, free_b, total_b)) {
            out_free_space = static_cast<int64_t>(free_b);
            out_total_space = static_cast<int64_t>(total_b);
            {
                std::lock_guard<std::mutex> cache_lock(g_space_cache_mtx);
                g_space_cache[2].free_space = out_free_space;
                g_space_cache[2].total_space = out_total_space;
                g_space_cache[2].last_query = std::chrono::steady_clock::now();
                g_space_cache[2].valid = true;
            }
            return true;
        }
        {
            std::lock_guard<std::mutex> cache_lock(g_space_cache_mtx);
            g_space_cache[2].valid = false;
        }
        return false;
#else
        out_total_space = 256ULL * 1024 * 1024 * 1024;
        out_free_space  = 128ULL * 1024 * 1024 * 1024;
        return true;
#endif
    }

#ifdef __SWITCH__
    // On Nexus-Atmosphere, ncmOpenContentStorage(SdCard) can be routed to USB when
    // install_route is active; query the physical SD card filesystem directly.
    if (storageId == 1 && installer::NexusUsbClient::instance().isSupported()) {
        FsFileSystem sd = {};
        if (R_SUCCEEDED(fsOpenSdCardFileSystem(&sd))) {
            char root[FS_MAX_PATH] = "/";
            s64 free_space = 0;
            s64 total_space = 0;
            Result rc = fsFsGetFreeSpace(&sd, root, &free_space);
            if (R_SUCCEEDED(rc)) {
                rc = fsFsGetTotalSpace(&sd, root, &total_space);
            }
            fsFsClose(&sd);
            if (R_SUCCEEDED(rc) && free_space >= 0 && total_space > 0 && free_space <= total_space) {
                {
                    std::lock_guard<std::mutex> cache_lock(g_space_cache_mtx);
                    g_space_cache[1].free_space = free_space;
                    g_space_cache[1].total_space = total_space;
                    g_space_cache[1].last_query = std::chrono::steady_clock::now();
                    g_space_cache[1].valid = true;
                }
                out_free_space = free_space;
                out_total_space = total_space;
                return true;
            }
        }
    }

    std::lock_guard<std::recursive_mutex> service_lock(g_switch_service_mutex);

    NcmContentStorage cs = {};
    NcmStorageId target_id = (storageId == 1) ? NcmStorageId_SdCard : NcmStorageId_BuiltInUser;

    Result rc = ncmInitialize();
    if (R_FAILED(rc)) {
        util::logLine("switch_utils: ncmInitialize failed, rc=" + std::to_string(rc));
        return false;
    }

    rc = ncmOpenContentStorage(&cs, target_id);
    if (R_FAILED(rc)) {
        util::logLine("switch_utils: ncmOpenContentStorage failed for storage=" + std::to_string(storageId) + ", rc=" + std::to_string(rc));
        ncmExit();
        return false;
    }

    s64 free_space = 0;
    s64 total_space = 0;
    rc = ncmContentStorageGetFreeSpaceSize(&cs, &free_space);
    if (R_SUCCEEDED(rc)) {
        rc = ncmContentStorageGetTotalSpaceSize(&cs, &total_space);
    }
    if (R_FAILED(rc)) {
        util::logLine("switch_utils: ncmContentStorage space query failed, rc=" + std::to_string(rc));
    }

    ncmContentStorageClose(&cs);
    ncmExit();

    if (R_FAILED(rc)) {
        return false;
    }

    {
        std::lock_guard<std::mutex> cache_lock(g_space_cache_mtx);
        g_space_cache[cache_idx].free_space = free_space;
        g_space_cache[cache_idx].total_space = total_space;
        g_space_cache[cache_idx].last_query = std::chrono::steady_clock::now();
        g_space_cache[cache_idx].valid = true;
    }

    out_free_space = free_space;
    out_total_space = total_space;
    return true;
#else
    // Mock space on host system (PC)
    if (storageId == 1) { // SD
        out_total_space = 64ULL * 1024 * 1024 * 1024; // 64 GB
        out_free_space  = 32ULL * 1024 * 1024 * 1024; // 32 GB free
    } else { // NAND
        out_total_space = 32ULL * 1024 * 1024 * 1024; // 32 GB
        out_free_space  = 16ULL * 1024 * 1024 * 1024; // 16 GB free
    }
    return true;
#endif
}

bool getStorageFreeSpace(int storageId, int64_t& out_free_space) {
    int64_t total = 0;
    return getStorageStats(storageId, out_free_space, total);
}

bool isNexusUsbSupported() {
    return installer::NexusUsbClient::instance().isSupported();
}

bool isNexusUsbConnected() {
    return installer::NexusUsbClient::instance().isDriveConnected();
}

bool getUsbStorageStats(int64_t& out_free_space, int64_t& out_total_space) {
    return getStorageStats(2, out_free_space, out_total_space);
}

bool getUsbStorageFreeSpace(int64_t& out_free_space) {
    int64_t total = 0;
    return getUsbStorageStats(out_free_space, total);
}

bool isSdCardFat32() {
#ifdef __SWITCH__
    static int cached_is_fat32 = -1;
    if (cached_is_fat32 != -1) return (cached_is_fat32 == 1);

    FsFileSystem* fs = fsdevGetDeviceFileSystem("sdmc");
    if (!fs) {
        cached_is_fat32 = 1;
        return true;
    }

    const char* testPath = "/switch/TorrentShopNX/cache/.fs_test";
    tsnx_ensure_parent_dirs(testPath);
    fsFsDeleteFile(fs, testPath);

    // Testing creation of standard file > 4 GiB without FsCreateOption_BigFile.
    // On FAT32, normal file creation with size > 0xFFFFFFFFULL fails immediately
    // with Result 0x2EE202 (Path/Size invalid for FAT).
    // On exFAT, it succeeds (or returns 0x2EE602 if free space is insufficient).
    Result rc = fsFsCreateFile(fs, testPath, 0x100000001ULL, 0);
    if (R_SUCCEEDED(rc)) {
        fsFsDeleteFile(fs, testPath);
        cached_is_fat32 = 0; // exFAT
        util::logLine("switch_utils: detected exFAT SD card filesystem");
    } else {
        cached_is_fat32 = 1; // FAT32
        util::logLine("switch_utils: detected FAT32 SD card filesystem (4GB limit active)");
    }
    return (cached_is_fat32 == 1);
#else
    const char* fake = std::getenv("TSNX_FAKE_FAT32");
    if (fake && std::string(fake) == "1") return true;
    return false;
#endif
}

SdkVersion getConsoleSdkVersion() {
    static SdkVersion cached_ver;
    static bool cached = false;
    if (cached) return cached_ver;

#ifdef __SWITCH__
    std::lock_guard<std::recursive_mutex> lock(g_switch_service_mutex);
    Result rc = setsysInitialize();
    if (R_SUCCEEDED(rc)) {
        SetSysFirmwareVersion fw = {};
        if (R_SUCCEEDED(setsysGetFirmwareVersion(&fw))) {
            cached_ver.major = fw.major;
            cached_ver.minor = fw.minor;
            cached_ver.micro = fw.micro;
            cached_ver.valid = true;
            util::logLine("switch_utils: detected console firmware/SDK: " + cached_ver.toString() + " (" + std::string(fw.display_version) + ")");
        }
        setsysExit();
    }
    if (!cached_ver.valid) {
        u32 hos = hosversionGet();
        if (hos > 0) {
            cached_ver.major = HOSVER_MAJOR(hos);
            cached_ver.minor = HOSVER_MINOR(hos);
            cached_ver.micro = HOSVER_MICRO(hos);
            cached_ver.valid = true;
            util::logLine("switch_utils: fallback console SDK from hosversion: " + cached_ver.toString());
        }
    }
#else
    // Mock console SDK version for PC development
    cached_ver.major = 18;
    cached_ver.minor = 1;
    cached_ver.micro = 0;
    cached_ver.valid = true;
#endif

    cached = true;
    return cached_ver;
}

double parseNszCompressionRatio(const std::string& image_format, uint64_t total_torrent_bytes) {
    if (image_format.empty()) {
        return 1.30;
    }

    std::string lower = image_format;
    for (char& c : lower) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }

    double ratio_from_pct = 0.0;
    double ratio_from_installed = 0.0;

    // 1. Search for percentage (e.g. "сжато ~46%", "сжато 46 %", "compressed ~50%")
    size_t pct_pos = image_format.find('%');
    if (pct_pos != std::string::npos && pct_pos > 0) {
        size_t i = pct_pos;
        while (i > 0 && (std::isdigit(static_cast<unsigned char>(image_format[i - 1])) ||
                         image_format[i - 1] == ' ' ||
                         image_format[i - 1] == '~')) {
            --i;
        }
        std::string digits;
        for (size_t k = i; k < pct_pos; ++k) {
            if (std::isdigit(static_cast<unsigned char>(image_format[k]))) {
                digits += image_format[k];
            }
        }
        if (!digits.empty()) {
            try {
                int pct = std::stoi(digits);
                if (pct >= 5 && pct <= 95) {
                    double r = 1.0 / (1.0 - (static_cast<double>(pct) / 100.0));
                    if (r >= 1.05 && r <= 6.0) {
                        ratio_from_pct = r;
                    }
                }
            } catch (...) {}
        }
    }

    // 2. Search for installed volume (e.g. "0.67 ГБ", "14.5 GB", "720 МБ")
    auto findUnit = [&](size_t& out_pos, uint64_t& out_multiplier) -> bool {
        size_t pos_gb = lower.find("gb");
        if (pos_gb != std::string::npos) {
            out_pos = pos_gb;
            out_multiplier = 1024ULL * 1024ULL * 1024ULL;
            return true;
        }
        size_t pos_mb = lower.find("mb");
        if (pos_mb != std::string::npos) {
            out_pos = pos_mb;
            out_multiplier = 1024ULL * 1024ULL;
            return true;
        }
        // UTF-8 Cyrillic ГБ / гб (\xD0\x93\xD0\x91 or \xD0\xB3\xD0\xB1)
        const std::string ru_gb_upper = "\xD0\x93\xD0\x91";
        const std::string ru_gb_lower = "\xD0\xB3\xD0\xB1";
        size_t pos_rugb = image_format.find(ru_gb_upper);
        if (pos_rugb == std::string::npos) pos_rugb = image_format.find(ru_gb_lower);
        if (pos_rugb != std::string::npos) {
            out_pos = pos_rugb;
            out_multiplier = 1024ULL * 1024ULL * 1024ULL;
            return true;
        }
        // UTF-8 Cyrillic МБ / мб (\xD0\x9C\xD0\x91 or \xD0\xBC\xD0\xB1)
        const std::string ru_mb_upper = "\xD0\x9C\xD0\x91";
        const std::string ru_mb_lower = "\xD0\xBC\xD0\xB1";
        size_t pos_rumb = image_format.find(ru_mb_upper);
        if (pos_rumb == std::string::npos) pos_rumb = image_format.find(ru_mb_lower);
        if (pos_rumb != std::string::npos) {
            out_pos = pos_rumb;
            out_multiplier = 1024ULL * 1024ULL;
            return true;
        }
        return false;
    };

    size_t unit_pos = std::string::npos;
    uint64_t multiplier = 0;
    if (findUnit(unit_pos, multiplier) && unit_pos > 0) {
        size_t end_num = unit_pos;
        while (end_num > 0 && image_format[end_num - 1] == ' ') {
            --end_num;
        }
        size_t start_num = end_num;
        while (start_num > 0) {
            char c = image_format[start_num - 1];
            if (std::isdigit(static_cast<unsigned char>(c)) || c == '.' || c == ',') {
                --start_num;
            } else {
                break;
            }
        }
        if (start_num < end_num) {
            std::string val_str = image_format.substr(start_num, end_num - start_num);
            std::replace(val_str.begin(), val_str.end(), ',', '.');
            try {
                double val = std::stod(val_str);
                uint64_t installed_bytes = static_cast<uint64_t>(val * static_cast<double>(multiplier));
                if (total_torrent_bytes > 0 && installed_bytes > 0) {
                    double r = static_cast<double>(installed_bytes) / static_cast<double>(total_torrent_bytes);
                    if (r >= 1.05 && r <= 6.0) {
                        ratio_from_installed = r;
                    }
                }
            } catch (...) {}
        }
    }

    if (ratio_from_installed > 0.0) {
        return ratio_from_installed;
    }
    if (ratio_from_pct > 0.0) {
        return ratio_from_pct;
    }

    if (lower.find("nsz") != std::string::npos || lower.find("xcz") != std::string::npos) {
        return 1.30;
    }
    return 1.0;
}

uint64_t parseTitleIdFromFileName(const std::string& name) {
    if (name.empty()) return 0;

    auto is16Hex = [](const char* s) -> bool {
        for (int i = 0; i < 16; ++i) {
            if (!std::isxdigit(static_cast<unsigned char>(s[i]))) return false;
        }
        return true;
    };

    auto toHex64 = [](const char* s) -> uint64_t {
        uint64_t val = 0;
        for (int i = 0; i < 16; ++i) {
            char c = s[i];
            uint8_t d = 0;
            if (c >= '0' && c <= '9') d = c - '0';
            else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
            else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
            else return 0;
            val = (val << 4) | d;
        }
        return val;
    };

    // Strategy 1: Look inside delimiters: [...] and (...)
    for (size_t i = 0; i < name.size(); ++i) {
        char openChar = name[i];
        if (openChar != '[' && openChar != '(') continue;
        char closeChar = (openChar == '[') ? ']' : ')';

        size_t closePos = name.find(closeChar, i + 1);
        if (closePos == std::string::npos) continue;

        std::string inside = name.substr(i + 1, closePos - i - 1);
        if (inside.size() >= 16) {
            for (size_t j = 0; j + 16 <= inside.size(); ++j) {
                if (is16Hex(&inside[j])) {
                    bool leftBoundary = (j == 0) || !std::isxdigit(static_cast<unsigned char>(inside[j - 1]));
                    bool rightBoundary = (j + 16 == inside.size()) || !std::isxdigit(static_cast<unsigned char>(inside[j + 16]));
                    if (leftBoundary && rightBoundary) {
                        uint64_t tid = toHex64(&inside[j]);
                        if (isSwitchTitleId(tid)) {
                            return tid;
                        }
                    }
                }
            }
        }
        i = closePos;
    }

    // Strategy 2: If no bracketed 16-hex found, check the filename base (without directory and extension)
    std::string base = name;
    size_t lastSlash = base.find_last_of("/\\");
    if (lastSlash != std::string::npos) {
        base = base.substr(lastSlash + 1);
    }
    size_t dot = base.rfind('.');
    if (dot != std::string::npos) {
        base = base.substr(0, dot);
    }

    if (base.size() >= 16) {
        for (size_t i = 0; i + 16 <= base.size(); ++i) {
            if (is16Hex(&base[i])) {
                bool leftBoundary = (i == 0) || !std::isxdigit(static_cast<unsigned char>(base[i - 1]));
                bool rightBoundary = (i + 16 == base.size()) || !std::isxdigit(static_cast<unsigned char>(base[i + 16]));
                if (leftBoundary && rightBoundary) {
                    uint64_t tid = toHex64(&base[i]);
                    if (isSwitchTitleId(tid)) {
                        return tid;
                    }
                }
            }
        }
    }

    return 0;
}

uint32_t parseVersionFromFileName(const std::string& name) {
    if (name.empty()) return 0;

    for (size_t i = 0; i < name.size(); ++i) {
        char delim = name[i];
        if (delim == '[' || delim == '(' || delim == '_' || delim == ' ') {
            if (i + 2 < name.size() && (name[i + 1] == 'v' || name[i + 1] == 'V') &&
                std::isdigit(static_cast<unsigned char>(name[i + 2]))) {
                size_t start = i + 2;
                size_t end = start;
                while (end < name.size() && std::isdigit(static_cast<unsigned char>(name[end]))) {
                    end++;
                }
                if (end > start) {
                    try {
                        std::string num_str = name.substr(start, end - start);
                        return static_cast<uint32_t>(std::stoul(num_str));
                    } catch (...) {}
                }
            }
        }
    }
    return 0;
}


InstalledGameInfo queryInstalledGame(uint64_t appId) {
    InstalledGameInfo info;
    if (appId == 0) return info;
    appId &= ~0x1FFFULL;
#ifdef __SWITCH__
    const uint64_t patchId = appId | 0x800ULL;
    {
        std::lock_guard<std::recursive_mutex> lock(g_switch_service_mutex);
        if (R_SUCCEEDED(ncmInitialize())) {
            for (NcmStorageId sid : {NcmStorageId_SdCard, NcmStorageId_BuiltInUser, NcmStorageId_GameCard}) {
                NcmContentMetaDatabase db;
                if (R_FAILED(ncmOpenContentMetaDatabase(&db, sid))) continue;
                NcmContentMetaKey key = {};
                if (R_SUCCEEDED(ncmContentMetaDatabaseGetLatestContentMetaKey(&db, &key, appId))) {
                    info.installed = true;
                }
                if (R_SUCCEEDED(ncmContentMetaDatabaseGetLatestContentMetaKey(&db, &key, patchId))) {
                    info.installed = true;
                    if (key.version > info.patchVersion) info.patchVersion = key.version;
                }
                ncmContentMetaDatabaseClose(&db);
            }
            ncmExit();
        }
    }
    if (!info.installed) return info;

    // The NACP of the installed base + update holds the "1.0.3" string
    auto ctrl = std::make_unique<NsApplicationControlData>();
    size_t ctrlSize = 0;
    std::lock_guard<std::recursive_mutex> lock(g_switch_service_mutex);
    if (R_SUCCEEDED(nsInitialize())) {
        if (R_SUCCEEDED(nsGetApplicationControlData(NsApplicationControlSource_Storage, appId, ctrl.get(),
                                                    sizeof(NsApplicationControlData), &ctrlSize)) &&
            ctrlSize >= sizeof(ctrl->nacp)) {
            info.displayVersion = sanitizeUtf8(ctrl->nacp.display_version, sizeof(ctrl->nacp.display_version));
        }
        nsExit();
    }
    if (info.installed) {
        try {
            std::ifstream f(std::string(TSNX_CACHE_DIR) + "/library_scan.json");
            if (f.is_open()) {
                nlohmann::json j = nlohmann::json::parse(f, nullptr, false);
                if (!j.is_discarded() && j.is_object() && j.contains("titles") && j["titles"].is_object()) {
                    char hex[17];
                    snprintf(hex, sizeof(hex), "%016llX", static_cast<unsigned long long>(appId));
                    if (j["titles"].contains(hex) && j["titles"][hex].is_object()) {
                        info.sdkVersion = j["titles"][hex].value("sdk", "");
                    }
                }
            }
        } catch (...) {}
    }
#else
    const char* env = std::getenv("TSNX_FAKE_INSTALLED");
    if (!env) return info;
    std::string list = env;
    size_t pos = 0;
    while (pos <= list.size()) {
        size_t comma = list.find(',', pos);
        std::string item = list.substr(pos, comma == std::string::npos ? std::string::npos : comma - pos);
        pos = (comma == std::string::npos) ? list.size() + 1 : comma + 1;
        std::string ver;
        size_t eq = item.find('=');
        if (eq != std::string::npos) {
            ver = item.substr(eq + 1);
            item = item.substr(0, eq);
        }
        if ((std::strtoull(item.c_str(), nullptr, 16) & ~0x1FFFULL) != appId) continue;
        // "1.0.2@131072": installed update number after '@'
        size_t at = ver.find('@');
        if (at != std::string::npos) {
            info.patchVersion = static_cast<uint32_t>(std::strtoul(ver.c_str() + at + 1, nullptr, 10));
            ver = ver.substr(0, at);
        }
        info.installed = true;
        info.displayVersion = ver.empty() ? "1.0.0" : ver;
        break;
    }
#endif
    return info;
}

} // namespace util
