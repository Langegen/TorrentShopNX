#include "ui_watchdog.h"
#include "log.h"

#ifdef __SWITCH__
#include <switch.h>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>
#include "../engine/thread_cfg.h"

extern "C" {
extern char __code_start;     // switch.ld: start of .text (link address 0)
extern char __rodata_start;   // switch.ld: end of executable code
}

namespace uiwd {
namespace {

constexpr u64 kStallNs      = 70ULL * 1000 * 1000;    // frame gap that counts as a stall (a visible hitch)
constexpr u64 kSampleNs     = 40ULL * 1000 * 1000;    // between samples of one stall
constexpr int kMaxSamples   = 4;                      // per stall
constexpr int kMaxLines     = 600;                    // per session, keeps log.txt small
constexpr u64 kPollNs       = 10ULL * 1000 * 1000;
constexpr int kStackWords   = 1024;                   // 8 KB of stack scanned
constexpr int kMaxFrames    = 14;

std::atomic<u64> g_last_beat_ns{0};
std::atomic<bool> g_running{false};
std::atomic<bool> g_focused{true};
std::atomic<uint32_t> g_focus_gen{0};
std::atomic<OsFocusCallback> g_os_focus_cb{nullptr};
Thread g_thread;
Handle g_ui_handle = INVALID_HANDLE;
u64 g_code_lo = 0, g_code_hi = 0;

u64 nowNs() { return armTicksToNs(armGetSystemTick()); }

bool inCode(u64 a) { return a >= g_code_lo && a < g_code_hi; }

struct Sample {
    bool ok = false;
    Result rc = 0;
    u64 pc = 0, lr = 0;
    int nframes = 0;
    u64 frames[kMaxFrames];
};

// Pause the UI thread, copy what we need, resume. Nothing in between may take
// a lock or allocate: the paused thread might hold the lock.
Sample sampleUi() {
    static u64 stack_copy[kStackWords];
    Sample s;
    if (!g_focused.load(std::memory_order_acquire) ||
        appletGetFocusState() != AppletFocusState_InFocus) {
        return s;
    }
    Result rc = svcSetThreadActivity(g_ui_handle, ThreadActivity_Paused);
    if (R_FAILED(rc)) { s.rc = rc; return s; }

    ThreadContext ctx;
    // The pause takes effect when the thread leaves the core; retry briefly.
    for (int i = 0; i < 50; i++) {
        rc = svcGetThreadContext3(&ctx, g_ui_handle);
        if (R_SUCCEEDED(rc)) break;
        svcSleepThread(100000);   // 0.1 ms
    }
    int nwords = 0;
    if (R_SUCCEEDED(rc)) {
        MemoryInfo mi;
        u32 pi = 0;
        u64 sp = ctx.sp;
        if (R_SUCCEEDED(svcQueryMemory(&mi, &pi, sp)) && (mi.perm & Perm_R)) {
            u64 end = mi.addr + mi.size;
            u64 avail = (end > sp) ? (end - sp) / 8 : 0;
            nwords = (int)(avail < (u64)kStackWords ? avail : (u64)kStackWords);
            std::memcpy(stack_copy, reinterpret_cast<const void*>(sp), (size_t)nwords * 8);
        }
    }
    svcSetThreadActivity(g_ui_handle, ThreadActivity_Runnable);

    if (R_FAILED(rc)) { s.rc = rc; return s; }
    s.ok = true;
    s.pc = ctx.pc.x;
    s.lr = ctx.lr;
    // Return addresses on the stack (the build omits frame pointers, so walk
    // the raw words): every value pointing into our code is a candidate.
    for (int i = 0; i < nwords && s.nframes < kMaxFrames; i++) {
        u64 v = stack_copy[i];
        if (inCode(v) && (v & 3) == 0) s.frames[s.nframes++] = v;
    }
    return s;
}

void logSample(u64 gap_ms, int idx, const Sample& s) {
    char buf[512];
    if (!s.ok) {
        if (s.rc == 0) return;
        std::snprintf(buf, sizeof(buf), "[uistall] gap=%llums sample=%d context unavailable rc=0x%x",
                      (unsigned long long)gap_ms, idx, (unsigned)s.rc);
        util::logLine(buf);
        return;
    }
    auto off = [](u64 a) -> unsigned long long {
        return inCode(a) ? (unsigned long long)(a - g_code_lo) : 0ULL;
    };
    int len = std::snprintf(buf, sizeof(buf), "[uistall] gap=%llums sample=%d pc=0x%llx lr=0x%llx stack=",
                            (unsigned long long)gap_ms, idx, off(s.pc), off(s.lr));
    for (int i = 0; i < s.nframes && len > 0 && len < (int)sizeof(buf) - 20; i++)
        len += std::snprintf(buf + len, sizeof(buf) - len, "%s0x%llx", i ? "," : "", off(s.frames[i]));
    util::logLine(buf);
}

void threadMain(void*) {
    u64 stall_beat = 0;      // beat value the current stall started from
    uint32_t stall_focus_gen = 0;
    int samples = 0;
    u64 next_sample = 0;
    int lines = 0;
    bool os_in_focus = true;
    bool wait_for_fresh_beat = false;
    u64 ignored_beat = 0;
    while (g_running.load(std::memory_order_relaxed)) {
        svcSleepThread(kPollNs);
        const bool cur_os_in_focus = (appletGetFocusState() == AppletFocusState_InFocus);
        if (!cur_os_in_focus) {
            if (os_in_focus) {
                os_in_focus = false;
                if (auto cb = g_os_focus_cb.load(std::memory_order_acquire)) {
                    cb(false);
                }
            }
            ignored_beat = g_last_beat_ns.load(std::memory_order_relaxed);
            wait_for_fresh_beat = true;
            stall_beat = 0;
            samples = 0;
            continue;
        }
        if (!g_focused.load(std::memory_order_acquire)) {
            ignored_beat = g_last_beat_ns.load(std::memory_order_relaxed);
            wait_for_fresh_beat = true;
            stall_beat = 0;
            samples = 0;
            continue;
        }
        u64 beat = g_last_beat_ns.load(std::memory_order_relaxed);
        if (beat == 0) {
            stall_beat = 0;
            samples = 0;
            continue;
        }
        if (wait_for_fresh_beat) {
            if (beat == ignored_beat) {
                continue;
            }
            wait_for_fresh_beat = false;
            if (!os_in_focus) {
                os_in_focus = true;
                if (auto cb = g_os_focus_cb.load(std::memory_order_acquire)) {
                    cb(true);
                }
            }
        } else if (!os_in_focus) {
            os_in_focus = true;
            if (auto cb = g_os_focus_cb.load(std::memory_order_acquire)) {
                cb(true);
            }
        }
        u64 now = nowNs();
        u64 gap = now > beat ? now - beat : 0;
        if (gap < kStallNs || gap > 60ULL * 1000 * 1000 * 1000) {
            if (stall_beat != 0 && samples > 0 && lines < kMaxLines &&
                stall_focus_gen == g_focus_gen.load(std::memory_order_acquire)) {
                // The frame that stalled ended at the new beat
                u64 total_ms = beat > stall_beat ? (beat - stall_beat) / 1000000ULL : 0;
                char buf[96];
                std::snprintf(buf, sizeof(buf), "[uistall] end, %d samples, frame=%llums", samples,
                              (unsigned long long)total_ms);
                util::logLine(buf);
                lines++;
            }
            stall_beat = 0;
            samples = 0;
            continue;
        }
        if (stall_beat != beat) {   // a new stall
            stall_beat = beat;
            stall_focus_gen = g_focus_gen.load(std::memory_order_acquire);
            samples = 0;
            next_sample = now;
        }
        if (samples < kMaxSamples && now >= next_sample && lines < kMaxLines) {
            Sample s = sampleUi();
            logSample(gap / 1000000ULL, samples, s);
            lines++;
            samples++;
            next_sample = now + kSampleNs;
        }
    }
}

} // namespace

void start() {
    if (g_running.load()) return;
    g_ui_handle = envGetMainThreadHandle();
    g_code_lo = reinterpret_cast<u64>(&__code_start);
    g_code_hi = reinterpret_cast<u64>(&__rodata_start);
    g_running.store(true);
    if (R_FAILED(threadCreate(&g_thread, threadMain, nullptr, nullptr, 0x8000,
                              TSNX_THREAD_ARGS(TSNX_CORE_WORK, 0x2B)))) {
        g_running.store(false);
        util::logLine("uiwd: thread create failed");
        return;
    }
    threadStart(&g_thread);
}

void beat() {
    g_last_beat_ns.store(nowNs(), std::memory_order_relaxed);
}

void setFocused(bool focused) {
    g_focus_gen.fetch_add(1, std::memory_order_release);
    g_focused.store(focused, std::memory_order_release);
    g_last_beat_ns.store(0, std::memory_order_relaxed);
}

void setOsFocusCallback(OsFocusCallback cb) {
    g_os_focus_cb.store(cb, std::memory_order_release);
}

void logCurrentStack(const char* tag) {
    const u64 lo = reinterpret_cast<u64>(&__code_start);
    const u64 hi = reinterpret_cast<u64>(&__rodata_start);
    auto off = [lo, hi](u64 a) -> unsigned long long {
        return (a >= lo && a < hi) ? (unsigned long long)(a - lo) : 0ULL;
    };

    volatile u64 marker = 0;
    u64 sp = reinterpret_cast<u64>(&marker);
    MemoryInfo mi;
    u32 pi = 0;
    int nwords = 0;
    if (R_SUCCEEDED(svcQueryMemory(&mi, &pi, sp)) && (mi.perm & Perm_R)) {
        u64 end = mi.addr + mi.size;
        u64 avail = (end > sp) ? (end - sp) / 8 : 0;
        nwords = (int)(avail < (u64)(kStackWords * 4) ? avail : (u64)(kStackWords * 4));
    }

    char buf[1024];
    int len = std::snprintf(buf, sizeof(buf), "[uistall] gap=0ms %s tid=0x%llx pc=0x0 lr=0x%llx stack=",
                            tag, (unsigned long long)threadGetCurHandle(),
                            off(reinterpret_cast<u64>(__builtin_return_address(0))));
    int frames = 0;
    const u64* words = reinterpret_cast<const u64*>(sp);
    for (int i = 0; i < nwords && frames < 40 && len > 0 && len < (int)sizeof(buf) - 24; i++) {
        u64 v = words[i];
        if (v >= lo && v < hi && (v & 3) == 0) {
            len += std::snprintf(buf + len, sizeof(buf) - len, "%s0x%llx", frames ? "," : "", off(v));
            frames++;
        }
    }
    util::logLine(buf);
}

void stop() {
    if (!g_running.exchange(false)) return;
    threadWaitForExit(&g_thread);
    threadClose(&g_thread);
}

} // namespace uiwd

#else

namespace uiwd {
void start() {}
void beat() {}
void setFocused(bool) {}
void setOsFocusCallback(OsFocusCallback) {}
void stop() {}
void logCurrentStack(const char*) {}
} // namespace uiwd

#endif
