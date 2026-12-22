// SPDX-License-Identifier: MIT
// Smoke TU: every portable public port header must compile and stay under
// clang-tidy. SDL3-only headers live in the remap test instead.
#include "haldx/cartridge.h"
#include "haldx/diag.h"
#include "haldx/hal.h"
#include "haldx/port/antimicrox.h"
#include "haldx/port/audio_mixer.h"
#include "haldx/port/audio_resampler.h"
#include "haldx/port/config.h"
#include "haldx/port/sdl_audio.h"
#include "haldx/runtime/frame_pacer.h"
#include "haldx/runtime/graphics_cache.h"

int main() {
    return 0;
}
