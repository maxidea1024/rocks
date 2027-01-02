#pragma once

#include <Audio/AudioEffect.h>
#include <Audio/SampleShaping.h>

// bit crusher 효과다(Docs/Design/AudioSystem 3.72.4절 — UE FSourceEffectBitCrusher).
namespace rocks::audio {

class BitCrusherEffect final : public AudioEffect {
public:
    BitCrusherEffect(uint32 sampleRate, uint32 channels,
                     const BitCrusherEffectParams& params) noexcept;

    AudioEffectKind Kind() const noexcept override {
        return AudioEffectKind::BitCrusher;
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
    void Apply(const BitCrusherEffectParams& params) noexcept;

    BitCrushSettings settings_;
    BitCrushState states_[MaxOutputChannels];
    uint32 sampleRate_ = 0;
    uint32 channels_ = 0;
};

} // namespace rocks::audio
