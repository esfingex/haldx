// SPDX-License-Identifier: MIT
// Generic SDL3 audio output for haldx cartridges.
//
// The cartridge owns the PCM mixer (DirectSound HLE, synthesis, streaming);
// the console provides the physical output. Keeping this here means a new game
// reuses the same mixer -> SDL3 path instead of copying the desktop glue.
#include <haldx/port/sdl_audio.h>

#include <SDL3/SDL.h>

#include <atomic>
#include <cstdio>
#include <vector>

#include <haldx/port/audio_mixer.h>

namespace haldx::port {

namespace {

PcmMixer* g_mixer = nullptr;
AudioRenderedCallback g_rendered = nullptr;
SDL_AudioStream* g_stream = nullptr;
std::atomic<bool> g_running{false};

void SDLCALL renderAudio(void*, SDL_AudioStream* output, int additional, int) {
    if (!g_running.load(std::memory_order_relaxed) || additional <= 0) {
        return;
    }
    const int frames = additional / static_cast<int>(sizeof(float) * 2);
    if (frames <= 0) {
        return;
    }
    static thread_local std::vector<float> buffer;
    buffer.assign(static_cast<size_t>(frames) * 2, 0.0f);
    if (g_mixer != nullptr) {
        g_mixer->render(buffer.data(), static_cast<unsigned>(frames));
    }
    SDL_PutAudioStreamData(output, buffer.data(), additional);
    if (g_rendered != nullptr) {
        g_rendered();
    }
}

} // namespace

bool startSdlAudio(PcmMixer& mixer, AudioRenderedCallback rendered) {
    if (g_stream != nullptr) {
        return true;
    }
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        std::fprintf(stderr, "haldx: SDL audio unavailable: %s\n", SDL_GetError());
        return false;
    }

    SDL_AudioSpec spec{};
    spec.format = SDL_AUDIO_F32;
    spec.channels = 2;
    spec.freq = 48000;

    g_stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec,
                                         renderAudio, nullptr);
    if (g_stream == nullptr) {
        std::fprintf(stderr, "haldx: SDL_OpenAudioDeviceStream failed: %s\n",
                     SDL_GetError());
        return false;
    }

    SDL_AudioSpec obtained{};
    if (SDL_GetAudioStreamFormat(g_stream, &obtained, nullptr)) {
        if (obtained.freq > 0) {
            spec.freq = obtained.freq;
        }
        if (obtained.channels > 0) {
            spec.channels = obtained.channels;
        }
    }

    g_mixer = &mixer;
    g_rendered = rendered;
    g_mixer->rate = static_cast<unsigned>(spec.freq);
    g_running.store(true, std::memory_order_release);
    if (!SDL_ResumeAudioStreamDevice(g_stream)) {
        std::fprintf(stderr, "haldx: SDL_ResumeAudioStreamDevice failed: %s\n",
                     SDL_GetError());
        g_running.store(false, std::memory_order_release);
        SDL_DestroyAudioStream(g_stream);
        g_stream = nullptr;
        g_mixer = nullptr;
        return false;
    }
    std::fprintf(stderr, "haldx: SDL audio %d Hz %d ch\n", spec.freq, spec.channels);
    return true;
}

void stopSdlAudio() {
    g_running.store(false, std::memory_order_release);
    if (g_stream != nullptr) {
        SDL_PauseAudioStreamDevice(g_stream);
        SDL_DestroyAudioStream(g_stream);
        g_stream = nullptr;
    }
    g_mixer = nullptr;
    g_rendered = nullptr;
}

} // namespace haldx::port
