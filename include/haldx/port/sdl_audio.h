// SPDX-License-Identifier: MIT
#ifndef HALDX_PORT_SDL_AUDIO_H
#define HALDX_PORT_SDL_AUDIO_H

#include <cstdint>

namespace haldx::port {

class PcmMixer;

// Called from the real-time audio callback after each rendered buffer.
using AudioRenderedCallback = void (*)();

// Opens an SDL3 float stereo stream that renders `mixer`.
bool startSdlAudio(PcmMixer& mixer, AudioRenderedCallback rendered = nullptr);

// Stops and releases the SDL3 stream (idempotent).
void stopSdlAudio();

// Lightweight counters for host-side audio telemetry. render_ns measures the
// time spent inside the SDL audio callback (mixer render + stream write).
struct SdlAudioStats {
    uint64_t callbacks = 0;
    uint64_t rendered_frames = 0;
    uint64_t render_ns = 0;
};

SdlAudioStats sdlAudioStats();
void resetSdlAudioStats();

} // namespace haldx::port
#endif /* HALDX_PORT_SDL_AUDIO_H */
