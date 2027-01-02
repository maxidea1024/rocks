#pragma once

#include <Audio/AudioEffect.h>
#include <Audio/SynthFilters.h>

// 필터 효과다(Docs/Design/AudioSystem 3.72.4절 — UE FSourceEffectFilter). 채널마다 상태를 따로
// 둔다.
namespace rocks::audio {

class FilterEffect final : public AudioEffect {
public:
    FilterEffect(uint32 sampleRate, uint32 channels, const FilterEffectParams& params) noexcept;

    AudioEffectKind Kind() const noexcept override {
        return AudioEffectKind::Filter;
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
    void Apply(const FilterEffectParams& params) noexcept;
    double Step(uint32 channel, double input) noexcept;
    void RecoverState(uint32 channel) noexcept;

    FilterEffectParams params_;
    StateVariableCoefficients stateVariable_;
    LadderCoefficients ladder_;
    double onePole_ = 0.0;
    StateVariableState stateVariableStates_[MaxOutputChannels];
    LadderState ladderStates_[MaxOutputChannels];
    double onePoleStates_[MaxOutputChannels] = {};
    uint32 sampleRate_ = 0;
    uint32 channels_ = 0;
};

} // namespace rocks::audio
