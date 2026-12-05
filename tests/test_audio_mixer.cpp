// SPDX-License-Identifier: MIT
// The PCM mixer is header-only and shared by every cartridge. These tests pin
// its observable contract: stereo gain, clipping statistics, loop end, the
// streaming mute and the 8-bit sample conversion.
#include "haldx/port/audio_mixer.h"
#include "test_util.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <vector>

namespace {

std::shared_ptr<haldx::port::PcmVoice> makeVoice(unsigned frames, int16_t left, int16_t right,
                                                 bool loop) {
    auto voice = std::make_shared<haldx::port::PcmVoice>();
    voice->channels = 2;
    voice->bits = 16;
    voice->rate = 48000;
    voice->frequency.store(48000);
    voice->loop.store(loop);
    voice->samples.resize(static_cast<size_t>(frames) * voice->block());
    for (unsigned frame = 0; frame < frames; ++frame) {
        const size_t offset = static_cast<size_t>(frame) * voice->block();
        std::memcpy(voice->samples.data() + offset, &left, sizeof(left));
        std::memcpy(voice->samples.data() + offset + sizeof(left), &right, sizeof(right));
    }
    voice->playing.store(true);
    return voice;
}

} // namespace

int main() {
    // Stereo gain and the non-loop end: after the last frame the voice stops
    // and the cursor resets, leaving the tail of the buffer silent.
    {
        haldx::port::PcmMixer mixer;
        auto voice = makeVoice(8, 16384, -16384, false);
        HALDX_CHECK(mixer.add(voice));
        std::array<float, 20> output{};
        mixer.render(output.data(), 10);
        HALDX_CHECK(std::abs(output[0] - 0.5F) < 0.001F);
        HALDX_CHECK(std::abs(output[1] + 0.5F) < 0.001F);
        HALDX_CHECK(!voice->playing.load());
        HALDX_CHECK(voice->position.load() == 0.0);
        HALDX_CHECK(output[16] == 0.0F && output[19] == 0.0F);
    }

    // Clipping is measured before clamping and both channels are counted.
    {
        haldx::port::PcmMixer mixer;
        auto voice = makeVoice(4, 32767, 32767, true);
        voice->left.store(2.0F);
        voice->right.store(2.0F);
        HALDX_CHECK(mixer.add(voice));
        std::array<float, 2> output{};
        mixer.render(output.data(), 1);
        HALDX_CHECK(output[0] == 1.0F && output[1] == 1.0F);
        HALDX_CHECK(mixer.clippedSamples == 2);
        HALDX_CHECK(mixer.peakAmplitude > 1.9F);
    }

    // A streaming loop whose guest stopped publishing is advanced but muted
    // instead of repeating the stale tail.
    {
        haldx::port::PcmMixer mixer;
        auto voice = makeVoice(4, 16384, 16384, true);
        for (int publish = 0; publish < 4; ++publish)
            voice->published();
        HALDX_CHECK(voice->streaming());
        voice->staleFrames.store(4);
        HALDX_CHECK(mixer.add(voice));
        std::array<float, 4> output{};
        output.fill(9.0F);
        mixer.render(output.data(), 2);
        HALDX_CHECK(output[0] == 0.0F && output[1] == 0.0F);
        HALDX_CHECK(output[2] == 0.0F && output[3] == 0.0F);
        HALDX_CHECK(voice->playing.load());
        HALDX_CHECK(voice->position.load() == 2.0);
    }

    // 8-bit mono conversion and block sizing.
    {
        haldx::port::PcmVoice voice;
        voice.channels = 1;
        voice.bits = 8;
        voice.samples = {128, 255, 0};
        HALDX_CHECK(voice.block() == 1);
        HALDX_CHECK(std::abs(haldx::port::PcmMixer::sample(voice, 0, 0)) < 0.001F);
        HALDX_CHECK(std::abs(haldx::port::PcmMixer::sample(voice, 1, 0) - 127.0F / 128.0F) <
                    0.001F);
        HALDX_CHECK(std::abs(haldx::port::PcmMixer::sample(voice, 2, 0) + 1.0F) < 0.001F);
    }

    return 0;
}
