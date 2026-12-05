// SPDX-License-Identifier: MIT
#ifndef HALDX_PORT_SDL_AUDIO_H
#define HALDX_PORT_SDL_AUDIO_H

namespace haldx::port {

class PcmMixer;

// Called from the real-time audio callback after each rendered buffer.
using AudioRenderedCallback = void (*)();

// Opens an SDL3 float stereo stream that renders `mixer`.
bool startSdlAudio(PcmMixer& mixer, AudioRenderedCallback rendered = nullptr);

// Stops and releases the SDL3 stream (idempotent).
void stopSdlAudio();

} // namespace haldx::port
#endif /* HALDX_PORT_SDL_AUDIO_H */
