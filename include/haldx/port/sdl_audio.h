// SPDX-License-Identifier: MIT
#pragma once

namespace haldx::port {

class PcmMixer;

// Called from the real-time audio callback after each rendered buffer.
using AudioRenderedCallback = void (*)();

// Opens an SDL3 float stereo stream that renders `mixer`.
bool startSdlAudio(PcmMixer& mixer, AudioRenderedCallback rendered = nullptr);

// Stops and releases the SDL3 stream (idempotent).
void stopSdlAudio();

} // namespace haldx::port
