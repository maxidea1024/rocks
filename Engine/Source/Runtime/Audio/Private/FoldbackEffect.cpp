#include "FoldbackEffect.h"

#include <Audio/Decibels.h>
#include <Audio/SampleShaping.h>
#include <Core/Assert.h>

// foldback 왜곡 효과다(Docs/Design/AudioSystem 3.72.4절 — UE FoldbackDistortion.cpp).
namespace rocks::audio {

FoldbackEffect::FoldbackEffect(uint32 channels, const FoldbackEffectParams& params) noexcept
    : channels_(channels) {
    Apply(params);
}

void FoldbackEffect::SetParameters(const AudioEffectParams& params) noexcept {
    ROCKS_ASSERT(params.kind == AudioEffectKind::Foldback);
    Apply(params.foldback);
}

void FoldbackEffect::Apply(const FoldbackEffectParams& params) noexcept {
    inputGain_ = DecibelsToLinear(params.inputGainDb);
    threshold_ = DecibelsToLinear(params.thresholdDb);
    outputGain_ = DecibelsToLinear(params.outputGainDb);
}

void FoldbackEffect::Process(const PlanarConstView& input, const PlanarConstView* key,
                             const PlanarView& output) noexcept {
    (void)key;
    ROCKS_ASSERT(input.channelCount == channels_ && output.channelCount == channels_ &&
                 input.frameCount == output.frameCount);
    for (uint32 channel = 0; channel < channels_; ++channel) {
        const float* source = input.channels[channel];
        float* target = output.channels[channel];
        for (uint32 frame = 0; frame < output.frameCount; ++frame) {
            target[frame] = static_cast<float>(outputGain_ *
                                               FoldSample(inputGain_ * source[frame], threshold_));
        }
    }
}

void FoldbackEffect::Reset() noexcept {
}

} // namespace rocks::audio
