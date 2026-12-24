// SPDX-License-Identifier: MIT
#ifndef HALDX_PORT_AUDIO_WATCHDOG_H
#define HALDX_PORT_AUDIO_WATCHDOG_H

#include <chrono>
#include <cstdint>
#include <haldx/port/audio_mixer.h>

namespace haldx::audio_watchdog {

// Record a successful audio callback render tick.
void notifyCallbackRendered();

// Service synthetic wall-clock time progression if the audio callback is
// delayed or stalled (device routing changes, device switch, capture, ...).
void serviceSyntheticClock(haldx::port::PcmMixer& mixer);

// Returns true if the audio stream was active but the callback stopped.
bool isCallbackStalled();

// Milliseconds since the last render callback (-1 when none has fired yet).
long long lastCallbackAgeMs();

// Cooldown tracker for stream reconnection to avoid audio HAL thrashing.
bool canAttemptReconnect();
void recordReconnectAttempt();

// Autonomous background watchdog that advances the synthetic DirectSound clock
// even while a guest render thread waits on audio locks.
void startWatchdogThread(haldx::port::PcmMixer& mixer);
void stopWatchdogThread();

} // namespace haldx::audio_watchdog
#endif /* HALDX_PORT_AUDIO_WATCHDOG_H */
