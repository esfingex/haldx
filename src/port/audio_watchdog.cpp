// SPDX-License-Identifier: MIT
#include <haldx/port/audio_watchdog.h>

#if defined(_WIN32)

namespace haldx::audio_watchdog {

void notifyCallbackRendered() {}
void serviceSyntheticClock(haldx::port::PcmMixer&) {}
bool isCallbackStalled() {
    return false;
}
long long lastCallbackAgeMs() {
    return -1;
}
bool canAttemptReconnect() {
    return true;
}
void recordReconnectAttempt() {}
void startWatchdogThread(haldx::port::PcmMixer&) {}
void stopWatchdogThread() {}

} // namespace haldx::audio_watchdog

#else

#include <algorithm>
#include <atomic>
#include <chrono>
#include <dlfcn.h>
#include <pthread.h>
#include <thread>

namespace haldx::audio_watchdog {
namespace {

std::atomic<long long> lastCallbackUs{0};

long long steadyMicroseconds() {
    return std::chrono::duration_cast<std::chrono::microseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

void* graphicsCacheHandle() {
    static void* handle = nullptr;
    if (handle == nullptr) {
        handle = dlopen("libgraphics_cache.so", RTLD_NOLOAD);
        if (handle == nullptr) {
            handle = dlopen("libgraphics_cache.so", RTLD_NOW | RTLD_GLOBAL);
        }
    }
    return handle;
}

} // namespace

void notifyCallbackRendered() {
    lastCallbackUs.store(steadyMicroseconds(), std::memory_order_relaxed);
    using FnNotify = void (*)();
    static auto fn =
        reinterpret_cast<FnNotify>(dlsym(graphicsCacheHandle(), "nfs_audio_watchdog_notify"));
    if (fn != nullptr) {
        fn();
    }
}

void serviceSyntheticClock(haldx::port::PcmMixer& mixer) {
    using FnAdvance = uint32_t (*)(uint32_t);
    static auto fn = reinterpret_cast<FnAdvance>(
        dlsym(graphicsCacheHandle(), "nfs_audio_watchdog_synthetic_advance"));
    if (fn != nullptr) {
        const uint32_t rate = mixer.rate != 0 ? mixer.rate : 48000;
        const uint32_t missed = fn(rate);
        if (missed > 0) {
            mixer.advance(missed);
        }
        return;
    }
    // No accelerated watchdog: advance the mixer from wall-clock time so
    // DirectSound buffer positions keep moving. Never do it while a real
    // output callback is alive, or positions advance twice.
    const long long callbackUs = lastCallbackUs.load(std::memory_order_relaxed);
    if (callbackUs != 0 && steadyMicroseconds() - callbackUs < 250000) {
        return;
    }
    static auto last = std::chrono::steady_clock::now();
    const auto now = std::chrono::steady_clock::now();
    const auto micros = std::chrono::duration_cast<std::chrono::microseconds>(now - last).count();
    if (micros <= 0) {
        return;
    }
    last = now;
    const uint32_t rate = mixer.rate != 0 ? mixer.rate : 48000;
    const uint64_t frames =
        static_cast<uint64_t>(rate) * static_cast<uint64_t>(micros) / 1000000ull;
    if (frames > 0) {
        mixer.advance(static_cast<unsigned>(std::min<uint64_t>(frames, 4096)));
    }
}

bool isCallbackStalled() {
    using FnStalled = int (*)();
    static auto fn =
        reinterpret_cast<FnStalled>(dlsym(graphicsCacheHandle(), "nfs_audio_watchdog_stalled"));
    return fn != nullptr ? (fn() != 0) : false;
}

long long lastCallbackAgeMs() {
    const long long callbackUs = lastCallbackUs.load(std::memory_order_relaxed);
    if (callbackUs == 0) {
        return -1;
    }
    return (steadyMicroseconds() - callbackUs) / 1000;
}

bool canAttemptReconnect() {
    using FnCan = int (*)();
    static auto fn =
        reinterpret_cast<FnCan>(dlsym(graphicsCacheHandle(), "nfs_audio_watchdog_can_reconnect"));
    return fn != nullptr ? (fn() != 0) : true;
}

void recordReconnectAttempt() {
    using FnRecord = void (*)();
    static auto fn = reinterpret_cast<FnRecord>(
        dlsym(graphicsCacheHandle(), "nfs_audio_watchdog_record_reconnect"));
    if (fn != nullptr) {
        fn();
    }
}

namespace {
std::thread s_watchdogThread;
std::atomic<bool> s_watchdogRunning{false};
} // namespace

void startWatchdogThread(haldx::port::PcmMixer& mixer) {
    if (s_watchdogRunning.exchange(true, std::memory_order_acq_rel)) {
        return;
    }
    s_watchdogThread = std::thread([&mixer]() {
        pthread_setname_np(pthread_self(), "haldx_audio_wdog");
        while (s_watchdogRunning.load(std::memory_order_relaxed)) {
            std::this_thread::sleep_for(std::chrono::milliseconds(15));
            serviceSyntheticClock(mixer);
        }
    });
}

void stopWatchdogThread() {
    if (!s_watchdogRunning.exchange(false, std::memory_order_acq_rel)) {
        return;
    }
    if (s_watchdogThread.joinable()) {
        s_watchdogThread.join();
    }
}

} // namespace haldx::audio_watchdog

#endif
