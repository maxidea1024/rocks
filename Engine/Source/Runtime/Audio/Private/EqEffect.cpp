#include "EqEffect.h"

#include <Core/Assert.h>

// EQ 효과다(Docs/Design/AudioSystem 3.47.4절).
namespace rocks::audio {

EqEffect::EqEffect(uint32 sampleRate, uint32 channels, const EqEffectParams& params) noexcept
    : sampleRate_(sampleRate), channels_(channels) {
    for (Biquad& band : bands_) {
        band = Biquad(channels);
    }

    Apply(params);
}

void EqEffect::SetParameters(const AudioEffectParams& params) noexcept {
    ROCKS_ASSERT(params.kind == AudioEffectKind::Eq);
    Apply(params.eq);
}

void EqEffect::Apply(const EqEffectParams& params) noexcept {
    params_ = params;
    for (uint32 index = 0; index < MaxEqBands; ++index) {
        const EqBand& band = params.bands[index];
        const bool active = index < params.bandCount && band.enabled;
        if (active) {
            // 끈 밴드는 처리하지 않아 상태가 멈춰 있다 — 다시 켤 때 옛 상태로 시작하지 않게 지운다.
            if (!active_[index]) {
                bands_[index].Reset();
            }

            bands_[index].SetParameters(BiquadType::ParametricEq, sampleRate_, band.frequency,
                                        band.bandwidth, band.gainDb);
        }

        active_[index] = active;
    }
}

void EqEffect::Process(const PlanarConstView& input, const PlanarConstView* key,
                       const PlanarView& output) noexcept {
    (void)key;
    ROCKS_ASSERT(input.channelCount == channels_ && output.channelCount == channels_ &&
                 input.frameCount == output.frameCount);
    for (uint32 channel = 0; channel < channels_; ++channel) {
        const float* source = input.channels[channel];
        float* target = output.channels[channel];
        for (uint32 frame = 0; frame < output.frameCount; ++frame) {
            target[frame] = source[frame];
        }
    }

    // 켠 밴드만 차례로 건다(UE는 끈 밴드도 그 값으로 거른다 — 07장).
    for (uint32 index = 0; index < params_.bandCount; ++index) {
        if (params_.bands[index].enabled) {
            bands_[index].Process(output);
        }
    }
}

void EqEffect::Reset() noexcept {
    for (Biquad& band : bands_) {
        band.Reset();
    }
}

} // namespace rocks::audio
