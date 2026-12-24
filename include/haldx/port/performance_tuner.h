// SPDX-License-Identifier: MIT
#ifndef HALDX_PORT_PERFORMANCE_TUNER_H
#define HALDX_PORT_PERFORMANCE_TUNER_H
#include <cstdint>
#include <string>

namespace haldx::port {

enum class ThreadRole : std::uint8_t { RENDER_MAIN, GUEST_AUDIO, BACKGROUND_WORKER };

// Probe SoC CPU topology (prime/performance vs efficiency cores).
void initTopology();
// Pin affinity and configure priority according to the thread's role.
void tuneThread(ThreadRole role, const char* name = nullptr);
// Report detected CPU cluster configuration for diagnostics.
std::string getTopologySummary();

} // namespace haldx::port
#endif /* HALDX_PORT_PERFORMANCE_TUNER_H */
