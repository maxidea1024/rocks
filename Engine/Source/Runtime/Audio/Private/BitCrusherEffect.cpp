#include "BitCrusherEffect.h"

#include <Core/Assert.h>

// bit crusher 효과다(Docs/Design/AudioSystem 3.72.4절 — UE BitCrusher.cpp).
namespace rocks::audio {

BitCrusherEffect::BitCrusherEffect(uint32 sampleRate, uint32 channels,
                                   const BitCrusherEffectParams& params) noexcept
    : sampleRate_(sampleRate), channels_(channels) {
    Apply(params);
}

void BitCrusherEffect::SetParameters(const AudioEffectParams& params) noexcept {
    ROCKS_ASSERT(params.kind == AudioEffectKind::BitCrusher);
    Apply(params.bitCrusher);
}

void BitCrusherEffect::Apply(const BitCrusherEffectParams& params) noexcept {
    settings_ = MakeBitCrush(params.sampleRate, params.bitDepth, static_cast<float>(sampleRate_));
}

void BitCrusherEffect::Process(const PlanarConstView& input, const PlanarConstView* key,
                               const PlanarView& output) noexcept {
    (void)key;
    ROCKS_ASSERT(input.channelCount == channels_ && output.channelCount == channels_ &&
                 input.frameCount == output.frameCount);
    for (uint32 channel = 0; channel < channels_; ++channel) {
        const float* source = input.channels[channel];
        float* target = output.channels[channel];
        for (uint32 frame = 0; frame < output.frameCount; ++frame) {
            target[frame] = StepBitCrush(settings_, states_[channel], source[frame]);
        }
    }
}

void BitCrusherEffect::Reset() noexcept {
    for (BitCrushState& state : states_) {
        state = BitCrushState{};
    }
}

} // namespace rocks::audio
