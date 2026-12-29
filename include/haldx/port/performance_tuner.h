// SPDX-License-Identifier: MIT
#ifndef HALDX_PORT_PERFORMANCE_TUNER_H
#define HALDX_PORT_PERFORMANCE_TUNER_H
#include <cstdint>
#include <string>

namespace haldx::port {

enum class ThreadRole : std::uint8_t { RENDER_MAIN, GUEST_AUDIO, BACKGROUND_WORKER };

enum class ThreadPolicy : std::uint8_t {
    AUTO = 0,      // pin main to fastest physical core, audio dedicated, workers to the rest
    ALL_CORES = 1, // leave placement to the OS scheduler (all allowed CPUs)
};

struct HardwareInfo {
    std::string cpu_model;
    std::string gpu_name;
    std::string fingerprint;
    int logical_cpus = 0;
    int physical_cores = 0;
    int numa_nodes = 1;
    bool smt = false;
    unsigned long max_freq_khz = 0;
    unsigned long cache_l3_kb = 0;
};

// Probe the machine (CPU topology, SMT siblings, frequencies/cache, GPU id)
// and cache a stable hardware fingerprint. Safe to call repeatedly.
const HardwareInfo& detectHardware();
std::string getHardwareSummary();
std::string getHardwareFingerprint();

// Probe SoC CPU topology (prime/performance vs efficiency cores).
void initTopology();
// Pin affinity and configure priority according to the thread's role.
void tuneThread(ThreadRole role, const char* name = nullptr);
// Report detected CPU cluster configuration for diagnostics.
std::string getTopologySummary();

// Select the generic placement policy (persisted calibration may override the
// initial default). Applies to subsequent tuneThread/autotuneStep calls.
void setThreadPolicy(ThreadPolicy policy);
ThreadPolicy getThreadPolicy();
const char* threadPolicyName(ThreadPolicy policy);

// Empirical per-machine auto-calibration. The caller feeds one measured frame
// window (avg_ms/cpu_ms) at a time; haldx tests candidate policies on the
// calling thread, picks the lowest avg_ms winner, persists it keyed by the
// hardware fingerprint and reuses it on later runs.
// Env: HALDX_AUTOTUNE=0 disables; HALDX_AUTOTUNE_WINDOWS=N (default 2);
// HALDX_AUTOTUNE_FILE overrides the cache file path.
void autotuneStart(bool force = false);
bool autotuneRunning();
ThreadPolicy autotuneStep(double avg_ms, double cpu_ms = 0.0);
std::string autotuneStatus();

} // namespace haldx::port
#endif /* HALDX_PORT_PERFORMANCE_TUNER_H */
