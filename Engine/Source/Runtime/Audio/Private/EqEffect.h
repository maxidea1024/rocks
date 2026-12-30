#pragma once

#include <Audio/AudioEffect.h>
#include <Audio/Biquad.h>

// EQ 효과다(Docs/Design/AudioSystem 3.47.4절 — UE FSubmixEffectSubmixEQ). 켠 밴드마다
// ParametricEq biquad를 차례로 모든 채널에 건다.
namespace rocks::audio {

class EqEffect final : public AudioEffect {
public:
    EqEffect(uint32 sampleRate, uint32 channels, const EqEffectParams& params) noexcept;

    AudioEffectKind Kind() const noexcept override {
        return AudioEffectKind::Eq;
    }

    void SetParameters(const AudioEffectParams& params) noexcept override;

    void Process(const PlanarConstView& input, const PlanarConstView* key,
                 const PlanarView& output) noexcept override;

    void Reset() noexcept override;

    uint32 Channels() const noexcept override {
        return channels_;
    }

    // biquad는 frame 수 제한이 없다(블록 상한까지).
    uint32 MaxFrames() const noexcept override {
        return MaxBlockFrames;
    }

private:
    void Apply(const EqEffectParams& params) noexcept;

    Biquad bands_[MaxEqBands];
    // 밴드가 지금 처리 중인지다(끔 → 켬이면 옛 상태를 지운다).
    bool active_[MaxEqBands] = {};
    EqEffectParams params_;
    uint32 sampleRate_ = 0;
    uint32 channels_ = 0;
};

} // namespace rocks::audio
