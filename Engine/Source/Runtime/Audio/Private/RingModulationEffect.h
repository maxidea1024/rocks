#pragma once

#include <Audio/AudioEffect.h>

// ring modulation 효과다(Docs/Design/AudioSystem 3.72.4절 — UE FSourceEffectRingModulation). 모든
// 채널이 오실레이터 하나를 함께 쓴다.
namespace rocks::audio {

class RingModulationEffect final : public AudioEffect {
public:
    RingModulationEffect(uint32 sampleRate, uint32 channels,
                         const RingModulationEffectParams& params) noexcept;

    AudioEffectKind Kind() const noexcept override {
        return AudioEffectKind::RingModulation;
    }

    void SetParameters(const AudioEffectParams& params) noexcept override;

    void Process(const PlanarConstView& input, const PlanarConstView* key,
                 const PlanarView& output) noexcept override;

    void Reset() noexcept override;

    uint32 Channels() const noexcept override {
        return channels_;
    }

    uint32 MaxFrames() const noexcept override {
        return MaxBlockFrames;
    }

private:
    void Apply(const RingModulationEffectParams& params) noexcept;

    RingModulationEffectParams params_;
    // [0, 1) 위상과 frame마다의 증가다.
    double phase_ = 0.0;
    double increment_ = 0.0;
    uint32 sampleRate_ = 0;
    uint32 channels_ = 0;
};

} // namespace rocks::audio
