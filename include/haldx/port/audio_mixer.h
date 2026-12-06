// SPDX-License-Identifier: MIT
#ifndef HALDX_PORT_AUDIO_MIXER_H
#define HALDX_PORT_AUDIO_MIXER_H
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#if !defined(_WIN32)
#include <dlfcn.h>
#endif
#include <haldx/port/audio_resampler.h>
#include <haldx/runtime/graphics_cache.h>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>
namespace haldx::port {
namespace detail {
inline void* resolveProcessSymbol(const char* name) {
#if defined(_WIN32)
    (void)name;
    return nullptr; // The generic path is used; the cartridge can still hook.
#else
    return dlsym(RTLD_DEFAULT, name);
#endif
}
} // namespace detail
struct PcmVoice {
    std::vector<uint8_t> samples;
    unsigned channels = 2, bits = 16, rate = 48000;
    std::atomic<uint32_t> frequency{48000};
    std::atomic<double> position{0};
    std::atomic<float> left{1.0f}, right{1.0f};
    std::atomic<bool> playing{false}, loop{false};
    // Streaming: a looping buffer the guest rewrites while it plays (music,
    // speech, the engine mix). Frames played since the last rewrite; once that
    // passes the whole ring the guest is not keeping up (loading screens hold
    // the machine) and the ring would repeat its last half second until it
    // resumes, so it is muted instead. Loops written once (sound effects) never
    // become streaming and keep looping.
    std::atomic<uint32_t> publishes{0};
    std::atomic<uint32_t> staleFrames{0};

    PcmVoice() = default;
    PcmVoice(const PcmVoice& o)
        : samples(o.samples), channels(o.channels), bits(o.bits), rate(o.rate),
          frequency(o.frequency.load(std::memory_order_relaxed)),
          position(o.position.load(std::memory_order_relaxed)),
          left(o.left.load(std::memory_order_relaxed)),
          right(o.right.load(std::memory_order_relaxed)),
          playing(o.playing.load(std::memory_order_relaxed)),
          loop(o.loop.load(std::memory_order_relaxed)),
          publishes(o.publishes.load(std::memory_order_relaxed)),
          staleFrames(o.staleFrames.load(std::memory_order_relaxed)) {}

    PcmVoice& operator=(const PcmVoice& o) {
        if (this != &o) {
            samples = o.samples;
            channels = o.channels;
            bits = o.bits;
            rate = o.rate;
            frequency.store(o.frequency.load(std::memory_order_relaxed), std::memory_order_relaxed);
            position.store(o.position.load(std::memory_order_relaxed), std::memory_order_relaxed);
            left.store(o.left.load(std::memory_order_relaxed), std::memory_order_relaxed);
            right.store(o.right.load(std::memory_order_relaxed), std::memory_order_relaxed);
            playing.store(o.playing.load(std::memory_order_relaxed), std::memory_order_relaxed);
            loop.store(o.loop.load(std::memory_order_relaxed), std::memory_order_relaxed);
            publishes.store(o.publishes.load(std::memory_order_relaxed), std::memory_order_relaxed);
            staleFrames.store(o.staleFrames.load(std::memory_order_relaxed),
                              std::memory_order_relaxed);
        }
        return *this;
    }

    [[nodiscard]] bool streaming() const {
        return loop.load(std::memory_order_relaxed) &&
               publishes.load(std::memory_order_relaxed) >= 4;
    }
    void published() {
        staleFrames.store(0, std::memory_order_release);
        if (playing.load(std::memory_order_relaxed))
            publishes.fetch_add(1, std::memory_order_relaxed);
    }
    [[nodiscard]] unsigned block() const {
        return channels * (bits / 8);
    }
};
class PcmMixer {
public:
    PcmMixer() {
        (void)nfs_audio::upsampleKernel();
    } // No filter construction in the real-time callback.
    std::mutex mutex;
    std::array<std::shared_ptr<PcmVoice>, 128> voices{};
    unsigned rate = 48000;
    // Protected by mutex, including callback updates. Inspect before clamping.
    uint64_t clippedSamples = 0;
    float peakAmplitude = 0;
    bool add(const std::shared_ptr<PcmVoice>& voice) {
        std::scoped_lock<std::mutex> lock(mutex);
        for (auto& slot : voices) {
            if (!slot) {
                slot = voice;
                return true;
            }
        }
        return false;
    }
    void remove(const std::shared_ptr<PcmVoice>& voice) {
        std::scoped_lock<std::mutex> lock(mutex);
        for (auto& slot : voices) {
            if (slot == voice)
                slot.reset();
        }
    }
    static float sample(const PcmVoice& voice, size_t frame, unsigned channel) {
        size_t offset =
            frame * voice.block() +
            static_cast<size_t>(std::min(channel, voice.channels - 1)) * (voice.bits / 8);
        if (voice.bits == 8)
            return (static_cast<int>(voice.samples[offset]) - 128) / 128.f;
        uint16_t word = static_cast<uint16_t>(voice.samples[offset]) |
                        (static_cast<uint16_t>(voice.samples[offset + 1]) << 8);
        return static_cast<int16_t>(word) / 32768.f;
    }
    void render(float* output, unsigned frames) {
        std::fill(output, output + static_cast<size_t>(frames) * 2, 0.f);
        const auto& kernel = nfs_audio::upsampleKernel();
        // The real-time audio callback must never suffer priority inversion
        // or block indefinitely on the guest emulation thread.
        std::unique_lock<std::mutex> lock(mutex, std::defer_lock);
        bool acquired = false;
        for (int spin = 0; spin < 100; ++spin) {
            if (lock.try_lock()) {
                acquired = true;
                break;
            }
#if defined(__aarch64__) && !defined(_MSC_VER)
            asm volatile("yield");
#endif
        }
        if (!acquired) {
            lock.lock();
        }
        for (auto& voice : voices) {
            if (!voice || !voice->playing.load(std::memory_order_relaxed) || voice->samples.empty())
                continue;
            size_t count = voice->samples.size() / voice->block();
            if (!count)
                continue;
            double step =
                static_cast<double>(voice->frequency.load(std::memory_order_relaxed)) / rate;
            double cur_pos = voice->position.load(std::memory_order_relaxed);
            uint32_t cur_stale = voice->staleFrames.load(std::memory_order_relaxed);
            if (voice->streaming() && cur_stale >= count) {
                voice->position.store(
                    std::fmod(cur_pos + step * frames, static_cast<double>(count)),
                    std::memory_order_relaxed);
                continue;
            }
            voice->staleFrames.fetch_add(static_cast<unsigned>(step * frames),
                                         std::memory_order_relaxed);
            static auto s_render_voice = reinterpret_cast<int (*)(
                float*, uint32_t, const VoiceDesc*, const float*, uint32_t, uint32_t, double*)>(
                detail::resolveProcessSymbol("nfs_audio_mixer_render_voice"));
            if (s_render_voice) {
                VoiceDesc desc;
                desc.samples = voice->samples.data();
                desc.bits = voice->bits;
                desc.channels = voice->channels;
                desc.total_frames = count;
                desc.position = cur_pos;
                desc.step = step;
                desc.loop_mode = voice->loop.load(std::memory_order_relaxed) ? 1 : 0;
                desc.gain_l = voice->left.load(std::memory_order_relaxed);
                desc.gain_r = voice->right.load(std::memory_order_relaxed);

                double next_pos = cur_pos;
                int still = s_render_voice(output, frames, &desc, kernel.weights[0].data(),
                                           nfs_audio::UpsampleKernel::phases,
                                           nfs_audio::UpsampleKernel::taps, &next_pos);
                voice->position.store(next_pos, std::memory_order_relaxed);
                if (!still) {
                    voice->playing.store(false, std::memory_order_relaxed);
                }
                continue;
            }
            for (unsigned frame = 0; frame < frames; ++frame) {
                cur_pos = voice->position.load(std::memory_order_relaxed);
                if (cur_pos >= count) {
                    if (voice->loop.load(std::memory_order_relaxed)) {
                        cur_pos = std::fmod(cur_pos, static_cast<double>(count));
                        voice->position.store(cur_pos, std::memory_order_relaxed);
                    } else {
                        voice->playing.store(false, std::memory_order_relaxed);
                        voice->position.store(0, std::memory_order_relaxed);
                        break;
                    }
                }
                auto a = static_cast<size_t>(cur_pos), b = a + 1;
                auto fraction = static_cast<float>(cur_pos - a);
                if (b == count)
                    b = voice->loop.load(std::memory_order_relaxed) ? 0 : a;
                float v_left = voice->left.load(std::memory_order_relaxed);
                float v_right = voice->right.load(std::memory_order_relaxed);
                if (step < 1) {
                    float phase = fraction * nfs_audio::UpsampleKernel::phases;
                    unsigned index = std::min(static_cast<unsigned>(phase),
                                              nfs_audio::UpsampleKernel::phases - 1);
                    float blend = phase - index, left = 0, right = 0;
                    float samples_l[16], samples_r[16];
                    for (unsigned tap = 0; tap < nfs_audio::UpsampleKernel::taps; ++tap) {
                        int64_t source = static_cast<int64_t>(a) + static_cast<int>(tap) - 7;
                        if (std::cmp_less(source, 0) || std::cmp_greater_equal(source, count)) {
                            if (voice->loop.load(std::memory_order_relaxed)) {
                                source %= static_cast<int64_t>(count);
                                if (source < 0)
                                    source += count;
                            } else
                                source = std::clamp(source, static_cast<int64_t>(0),
                                                    static_cast<int64_t>(count) - 1);
                        }
                        samples_l[tap] = sample(*voice, static_cast<size_t>(source), 0);
                        samples_r[tap] = sample(*voice, static_cast<size_t>(source), 1);
                    }
                    static auto s_simd_resample =
                        reinterpret_cast<void (*)(const float*, const float*, const float*,
                                                  const float*, float, float*, float*)>(
                            detail::resolveProcessSymbol("nfs_audio_resample_sinc_simd"));
                    if (s_simd_resample) {
                        s_simd_resample(samples_l, samples_r, kernel.weights[index].data(),
                                        kernel.weights[index + 1].data(), blend, &left, &right);
                    } else {
                        for (unsigned tap = 0; tap < nfs_audio::UpsampleKernel::taps; ++tap) {
                            float weight =
                                kernel.weights[index][tap] +
                                (kernel.weights[index + 1][tap] - kernel.weights[index][tap]) *
                                    blend;
                            left += samples_l[tap] * weight;
                            right += samples_r[tap] * weight;
                        }
                    }
                    output[static_cast<size_t>(frame) * 2] += left * v_left;
                    output[static_cast<size_t>(frame) * 2 + 1] += right * v_right;
                    // Advance the cursor like the step>=1 branch below: without
                    // this, an upscaled voice (step<1, e.g. 22050 Hz movies)
                    // renders but its DirectSound play cursor never moves, and
                    // any guest thread waiting on GetCurrentPosition spins
                    // forever holding the movie mutex (the 2026-12-06 intro
                    // wedge when libgraphics_cache.so was unavailable).
                    voice->position.store(cur_pos + step, std::memory_order_relaxed);
                } else {
                    static auto s_render_linear = reinterpret_cast<int (*)(
                        float*, uint32_t, const uint8_t*, uint32_t, uint32_t, size_t, double,
                        double, int, float, float, double*)>(
                        detail::resolveProcessSymbol("nfs_audio_mixer_render_linear"));
                    if (s_render_linear) {
                        double next_pos = cur_pos;
                        int still = s_render_linear(
                            output + static_cast<size_t>(frame) * 2, frames - frame,
                            voice->samples.data(), voice->bits, voice->channels, count, cur_pos,
                            step, voice->loop.load(std::memory_order_relaxed) ? 1 : 0, v_left,
                            v_right, &next_pos);
                        voice->position.store(next_pos, std::memory_order_relaxed);
                        if (!still) {
                            voice->playing.store(false, std::memory_order_relaxed);
                        }
                        break;
                    }
                    for (unsigned channel = 0; channel < 2; ++channel) {
                        float first = sample(*voice, a, channel),
                              second = sample(*voice, b, channel);
                        output[static_cast<size_t>(frame) * 2 + channel] +=
                            (first + (second - first) * fraction) * (channel ? v_right : v_left);
                    }
                    voice->position.store(cur_pos + step, std::memory_order_relaxed);
                }
            }
        }
        static auto s_clamp_stats = reinterpret_cast<void (*)(float*, size_t, float*, uint64_t*)>(
            detail::resolveProcessSymbol("nfs_audio_mixer_clamp_and_stats"));
        if (s_clamp_stats) {
            s_clamp_stats(output, static_cast<size_t>(frames) * 2, &peakAmplitude, &clippedSamples);
        } else {
            for (unsigned i = 0; i < frames * 2; ++i) {
                float amplitude = std::abs(output[i]);
                peakAmplitude = std::max(peakAmplitude, amplitude);
                if (amplitude > 1.f)
                    ++clippedSamples;
                output[i] = std::clamp(output[i], -1.f, 1.f);
            }
        }
    }
    void advance(unsigned frames) {
        if (!frames)
            return;
        std::unique_lock<std::mutex> lock(mutex, std::defer_lock);
        if (!lock.try_lock())
            return;
        static auto s_advance_voices =
            reinterpret_cast<void (*)(VoiceAdvanceState*, size_t, uint32_t)>(
                detail::resolveProcessSymbol("nfs_audio_mixer_advance_voices"));
        if (s_advance_voices) {
            std::array<VoiceAdvanceState, 128> batch{};
            std::array<PcmVoice*, 128> active_ptrs{};
            size_t batch_count = 0;
            for (auto& voice : voices) {
                if (!voice || !voice->playing.load(std::memory_order_relaxed) ||
                    voice->samples.empty())
                    continue;
                size_t count = voice->samples.size() / voice->block();
                if (!count)
                    continue;
                auto& st = batch[batch_count];
                st.position = voice->position.load(std::memory_order_relaxed);
                st.stale_frames =
                    static_cast<double>(voice->staleFrames.load(std::memory_order_relaxed));
                st.step =
                    static_cast<double>(voice->frequency.load(std::memory_order_relaxed)) / rate;
                st.count = count;
                st.loop_mode = voice->loop.load(std::memory_order_relaxed) ? 1 : 0;
                st.is_streaming = voice->streaming() ? 1 : 0;
                st.is_playing = 1;
                active_ptrs[batch_count] = voice.get();
                batch_count++;
            }
            if (batch_count > 0) {
                s_advance_voices(batch.data(), batch_count, frames);
                for (size_t i = 0; i < batch_count; ++i) {
                    auto* v = active_ptrs[i];
                    v->position.store(batch[i].position, std::memory_order_relaxed);
                    v->staleFrames.store(static_cast<uint32_t>(batch[i].stale_frames),
                                         std::memory_order_relaxed);
                    if (!batch[i].is_playing) {
                        v->playing.store(false, std::memory_order_relaxed);
                    }
                }
                return;
            }
        }
        for (auto& voice : voices) {
            if (!voice || !voice->playing.load(std::memory_order_relaxed) || voice->samples.empty())
                continue;
            size_t count = voice->samples.size() / voice->block();
            if (!count)
                continue;
            double step =
                static_cast<double>(voice->frequency.load(std::memory_order_relaxed)) / rate;
            double cur_pos = voice->position.load(std::memory_order_relaxed);
            uint32_t cur_stale = voice->staleFrames.load(std::memory_order_relaxed);
            if (voice->streaming() && cur_stale >= count) {
                voice->position.store(
                    std::fmod(cur_pos + step * frames, static_cast<double>(count)),
                    std::memory_order_relaxed);
                continue;
            }
            voice->staleFrames.fetch_add(static_cast<unsigned>(step * frames),
                                         std::memory_order_relaxed);
            cur_pos += step * frames;
            if (cur_pos >= count) {
                if (voice->loop.load(std::memory_order_relaxed))
                    voice->position.store(std::fmod(cur_pos, static_cast<double>(count)),
                                          std::memory_order_relaxed);
                else {
                    voice->playing.store(false, std::memory_order_relaxed);
                    voice->position.store(0, std::memory_order_relaxed);
                }
            } else {
                voice->position.store(cur_pos, std::memory_order_relaxed);
            }
        }
    }
};
} // namespace haldx::port
#endif /* HALDX_PORT_AUDIO_MIXER_H */
