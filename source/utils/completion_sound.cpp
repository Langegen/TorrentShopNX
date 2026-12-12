#include "completion_sound.h"
#include "log.h"
#include "../config/config.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <mutex>

#ifdef __SWITCH__
#include <switch.h>
#include <malloc.h>
#include <cstring>
#include "../engine/thread_cfg.h"
#elif defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

extern std::atomic<bool> g_appExiting;

namespace util {

namespace {

std::mutex s_sound_mutex;
std::chrono::steady_clock::time_point s_last_sound_at{};

#ifdef __SWITCH__
std::condition_variable s_sound_cv;
Thread s_sound_thread{};
bool s_sound_pending = false;
bool s_sound_thread_started = false;
bool s_sound_thread_ok = false;
bool s_sound_stopping = false;

static void synthesizeChime(int16_t* samples, size_t frames, u32 sampleRate, u32 channels) {
    constexpr double kPi = 3.14159265358979323846;
    const size_t note1End = static_cast<size_t>(sampleRate * 0.11); // 110 ms C6 (1046.5 Hz)
    const size_t note2Start = static_cast<size_t>(sampleRate * 0.09);

    for (size_t i = 0; i < frames; ++i) {
        double val = 0.0;
        const double t = static_cast<double>(i) / static_cast<double>(sampleRate);

        if (i < note1End) {
            double localT = t;
            double env = 1.0 - std::exp(-localT / 0.008);
            env *= std::exp(-localT / 0.06);
            val += std::sin(2.0 * kPi * 1046.50 * localT) * env;
        }
        if (i >= note2Start) {
            double localT = static_cast<double>(i - note2Start) / static_cast<double>(sampleRate);
            double env = 1.0 - std::exp(-localT / 0.008);
            env *= std::exp(-localT / 0.11);
            val += std::sin(2.0 * kPi * 1318.51 * localT) * env;
        }

        // Gentle fade-out on last 20ms to guarantee zero click
        const size_t fadeFrames = static_cast<size_t>(sampleRate * 0.02);
        if (frames > fadeFrames && i >= frames - fadeFrames) {
            double remain = static_cast<double>(frames - i) / static_cast<double>(fadeFrames);
            val *= remain;
        }

        double scaled = val * 0.22 * 32767.0;
        if (scaled > 32767.0) scaled = 32767.0;
        if (scaled < -32767.0) scaled = -32767.0;
        int16_t pcm = static_cast<int16_t>(scaled);
        for (u32 ch = 0; ch < channels; ++ch) {
            samples[i * channels + ch] = pcm;
        }
    }
}

static void playOneShotAudout() {
    if (s_sound_stopping || g_appExiting.load()) return;

    Result rc = audoutInitialize();
    if (R_FAILED(rc)) {
        util::logLine("completion_sound: audoutInitialize failed rc=" + std::to_string(rc));
        return;
    }

    u32 sampleRate = audoutGetSampleRate();
    if (sampleRate == 0) sampleRate = 48000;
    u32 channels = audoutGetChannelCount();
    if (channels == 0) channels = 2;

    const size_t frames = static_cast<size_t>(sampleRate * 0.36);
    const size_t dataSize = frames * channels * sizeof(int16_t);
    const size_t alignedSize = (dataSize + 0xFFFULL) & ~0xFFFULL;

    void* rawBuf = memalign(0x1000, alignedSize);
    if (!rawBuf) {
        audoutExit();
        return;
    }
    std::memset(rawBuf, 0, alignedSize);
    synthesizeChime(static_cast<int16_t*>(rawBuf), frames, sampleRate, channels);

    rc = audoutStartAudioOut();
    if (R_SUCCEEDED(rc)) {
        AudioOutBuffer buf{};
        buf.next = nullptr;
        buf.buffer = rawBuf;
        buf.buffer_size = alignedSize;
        buf.data_size = dataSize;
        buf.data_offset = 0;

        rc = audoutAppendAudioOutBuffer(&buf);
        if (R_SUCCEEDED(rc)) {
            AudioOutBuffer* released = nullptr;
            u32 releasedCount = 0;
            for (int attempt = 0; attempt < 12; ++attempt) {
                if (s_sound_stopping || g_appExiting.load()) break;
                Result wrc = audoutWaitPlayFinish(&released, &releasedCount, 100000000ULL);
                if (R_SUCCEEDED(wrc)) break;
            }
        } else {
            util::logLine("completion_sound: audoutAppendAudioOutBuffer failed rc=" + std::to_string(rc));
        }
        audoutStopAudioOut();
    } else {
        util::logLine("completion_sound: audoutStartAudioOut failed rc=" + std::to_string(rc));
    }

    audoutExit();
    std::free(rawBuf);
}

static void soundThreadMain() {
    std::unique_lock<std::mutex> lock(s_sound_mutex);
    while (!s_sound_stopping && !g_appExiting.load()) {
        s_sound_cv.wait_for(lock, std::chrono::milliseconds(500), [] {
            return s_sound_pending || s_sound_stopping || g_appExiting.load();
        });
        if (s_sound_stopping || g_appExiting.load()) break;
        if (!s_sound_pending) continue;
        s_sound_pending = false;

        lock.unlock();
        playOneShotAudout();
        lock.lock();
    }
}
#endif

} // namespace

void playDownloadCompleteSound(bool ignoreConfig) {
    if (g_appExiting.load()) return;
    if (!ignoreConfig && !config::ConfigManager::instance().getDownloadCompleteSound()) {
        return;
    }

    const auto now = std::chrono::steady_clock::now();
    {
        std::lock_guard<std::mutex> lock(s_sound_mutex);
        if (!ignoreConfig && s_last_sound_at.time_since_epoch().count() != 0 &&
            std::chrono::duration_cast<std::chrono::milliseconds>(now - s_last_sound_at).count() < 2000) {
            return;
        }
        s_last_sound_at = now;

#ifdef __SWITCH__
        if (s_sound_stopping) return;
        if (!s_sound_thread_started) {
            s_sound_thread_started = true;
            if (R_FAILED(threadCreate(&s_sound_thread, [](void*) { soundThreadMain(); }, nullptr, nullptr, 0x4000,
                                      TSNX_THREAD_ARGS(TSNX_CORE_WORK, 0x2C)))) {
                s_sound_thread_ok = false;
                util::logLine("completion_sound: threadCreate failed, audio chime disabled");
                return;
            }
            if (R_FAILED(threadStart(&s_sound_thread))) {
                threadClose(&s_sound_thread);
                s_sound_thread_ok = false;
                util::logLine("completion_sound: threadStart failed, audio chime disabled");
                return;
            }
            s_sound_thread_ok = true;
        }
        if (!s_sound_thread_ok) return;
        s_sound_pending = true;
        s_sound_cv.notify_one();
#endif
    }

#ifndef __SWITCH__
    util::logLine("completion_sound: play chime");
#ifdef _WIN32
    MessageBeep(MB_OK);
#endif
#endif
}

void shutdownCompletionSound() {
#ifdef __SWITCH__
    bool should_join = false;
    {
        std::lock_guard<std::mutex> lock(s_sound_mutex);
        s_sound_stopping = true;
        s_sound_pending = false;
        should_join = s_sound_thread_ok;
        s_sound_thread_ok = false;
    }
    s_sound_cv.notify_all();
    if (should_join) {
        threadWaitForExit(&s_sound_thread);
        threadClose(&s_sound_thread);
        util::logLine("completion_sound: worker thread stopped");
    }
#endif
}

} // namespace util
