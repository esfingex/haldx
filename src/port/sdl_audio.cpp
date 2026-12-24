// SPDX-License-Identifier: MIT
// Generic SDL3 audio output for haldx cartridges.
//
// The cartridge owns the PCM mixer (DirectSound HLE, synthesis, streaming);
// the console provides the physical output. Keeping this here means a new game
// reuses the same mixer -> SDL3 path instead of copying the desktop glue.
#include <SDL3/SDL.h>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <haldx/port/audio_mixer.h>
#include <haldx/port/sdl_audio.h>
#include <vector>

namespace haldx::port {

namespace {

PcmMixer* g_mixer = nullptr;
AudioRenderedCallback g_rendered = nullptr;
SDL_AudioStream* g_stream = nullptr;
std::atomic<bool> g_running{false};
std::atomic<uint64_t> g_callbacks{0};
std::atomic<uint64_t> g_rendered_frames{0};
std::atomic<uint64_t> g_render_ns{0};

void SDLCALL renderAudio(void*, SDL_AudioStream* output, int additional, int) {
    if (!g_running.load(std::memory_order_relaxed) || additional <= 0) {
        return;
    }
    const int frames = additional / static_cast<int>(sizeof(float) * 2);
    if (frames <= 0) {
        return;
    }
    const auto start = std::chrono::steady_clock::now();
    static thread_local std::vector<float> buffer;
    buffer.assign(static_cast<size_t>(frames) * 2, 0.0f);
    if (g_mixer != nullptr) {
        g_mixer->render(buffer.data(), static_cast<unsigned>(frames));
    }
    SDL_PutAudioStreamData(output, buffer.data(), additional);
    if (g_rendered != nullptr) {
        g_rendered();
    }
    const auto spent = std::chrono::steady_clock::now() - start;
    g_callbacks.fetch_add(1, std::memory_order_relaxed);
    g_rendered_frames.fetch_add(static_cast<uint64_t>(frames), std::memory_order_relaxed);
    g_render_ns.fetch_add(
        static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(spent).count()),
        std::memory_order_relaxed);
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

    g_stream =
        SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, renderAudio, nullptr);
    if (g_stream == nullptr) {
        std::fprintf(stderr, "haldx: SDL_OpenAudioDeviceStream failed: %s\n", SDL_GetError());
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
        std::fprintf(stderr, "haldx: SDL_ResumeAudioStreamDevice failed: %s\n", SDL_GetError());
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

SdlAudioStats sdlAudioStats() {
    SdlAudioStats stats;
    stats.callbacks = g_callbacks.load(std::memory_order_relaxed);
    stats.rendered_frames = g_rendered_frames.load(std::memory_order_relaxed);
    stats.render_ns = g_render_ns.load(std::memory_order_relaxed);
    return stats;
}

void resetSdlAudioStats() {
    g_callbacks.store(0, std::memory_order_relaxed);
    g_rendered_frames.store(0, std::memory_order_relaxed);
    g_render_ns.store(0, std::memory_order_relaxed);
}

} // namespace haldx::port
