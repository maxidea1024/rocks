#pragma once

#include <Audio/AudioEffect.h>
#include <Audio/SampleShaping.h>

// wave shaper 효과다(Docs/Design/AudioSystem 3.72.4절 — UE FSourceEffectWaveShaper, arctangent
// 모양). 상태가 없다.
namespace rocks::audio {

class WaveShaperEffect final : public AudioEffect {
public:
    WaveShaperEffect(uint32 channels, const WaveShaperEffectParams& params) noexcept;

    AudioEffectKind Kind() const noexcept override {
        return AudioEffectKind::WaveShaper;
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
    void Apply(const WaveShaperEffectParams& params) noexcept;

    WaveShaperSettings settings_;
    double outputGain_ = 1.0;
    uint32 channels_ = 0;
};

} // namespace rocks::audio
