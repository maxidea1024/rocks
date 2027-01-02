#include "WaveShaperEffect.h"

#include <Audio/Decibels.h>
#include <Core/Assert.h>

// wave shaper 효과다(Docs/Design/AudioSystem 3.72.4절 — UE WaveShaper.cpp).
namespace rocks::audio {

WaveShaperEffect::WaveShaperEffect(uint32 channels, const WaveShaperEffectParams& params) noexcept
    : channels_(channels) {
    Apply(params);
}

void WaveShaperEffect::SetParameters(const AudioEffectParams& params) noexcept {
    ROCKS_ASSERT(params.kind == AudioEffectKind::WaveShaper);
    Apply(params.waveShaper);
}

void WaveShaperEffect::Apply(const WaveShaperEffectParams& params) noexcept {
    settings_ = MakeWaveShaper(params.amount);
    outputGain_ = DecibelsToLinear(params.outputGainDb);
}

void WaveShaperEffect::Process(const PlanarConstView& input, const PlanarConstView* key,
                               const PlanarView& output) noexcept {
    (void)key;
    ROCKS_ASSERT(input.channelCount == channels_ && output.channelCount == channels_ &&
                 input.frameCount == output.frameCount);
    for (uint32 channel = 0; channel < channels_; ++channel) {
        const float* source = input.channels[channel];
        float* target = output.channels[channel];
        for (uint32 frame = 0; frame < output.frameCount; ++frame) {
            target[frame] = static_cast<float>(
                outputGain_ * ShapeSample(WaveShaperType::InverseTangent, settings_,
                                          static_cast<double>(source[frame]) * settings_.amount));
        }
    }
}

void WaveShaperEffect::Reset() noexcept {
}

} // namespace rocks::audio
