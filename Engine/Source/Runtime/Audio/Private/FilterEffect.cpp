#include "FilterEffect.h"

#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>

// 필터 효과다(Docs/Design/AudioSystem 3.72.4절 — UE SourceEffectFilter.cpp·Filter.cpp).
namespace rocks::audio {

namespace {

// band-stop은 high-pass와 low-pass의 평균이다(UE BandStopParam 기본값).
constexpr double BandStopMix = 0.5;
// ladder 출력(포화한 입력, 1극마다의 출력)을 섞는 비율이다(UE FLadderFilter::Update).
constexpr double LadderHighPassMix[LadderStageCount + 1] = {1.0, -4.0, 6.0, -4.0, 1.0};
constexpr double LadderBandPassMix[LadderStageCount + 1] = {0.0, 0.0, 4.0, -8.0, 4.0};

double Mix(const LadderOutputs& outputs, const double (&factors)[LadderStageCount + 1]) noexcept {
    double sum = 0.0;
    for (uint32 tap = 0; tap <= LadderStageCount; ++tap) {
        sum += outputs.taps[tap] * factors[tap];
    }

    return sum;
}

} // namespace

FilterEffect::FilterEffect(uint32 sampleRate, uint32 channels,
                           const FilterEffectParams& params) noexcept
    : sampleRate_(sampleRate), channels_(channels) {
    Apply(params);
}

void FilterEffect::SetParameters(const AudioEffectParams& params) noexcept {
    ROCKS_ASSERT(params.kind == AudioEffectKind::Filter);
    Apply(params.filter);
}

void FilterEffect::Apply(const FilterEffectParams& params) noexcept {
    // 회로가 바뀌면 그 회로가 예전에 남긴 상태로 시작하지 않는다.
    if (params.circuit != params_.circuit) {
        Reset();
    }

    params_ = params;
    const double gain = SynthFilterGain(params.cutoffHz, sampleRate_);
    const double resonance = math::Clamp(static_cast<double>(params.q), SynthFilterMinResonance,
                                         SynthFilterMaxResonance);
    onePole_ = OnePoleFeedForward(gain);
    stateVariable_ = MakeStateVariable(gain, resonance);
    ladder_ = MakeLadder(gain, resonance);
}

double FilterEffect::Step(uint32 channel, double input) noexcept {
    switch (params_.circuit) {
    case FilterEffectCircuit::OnePole: {
        const double low = StepOnePole(onePole_, onePoleStates_[channel], input);
        return params_.type == FilterEffectType::HighPass ? input - low : low;
    }
    case FilterEffectCircuit::StateVariable: {
        const StateVariableOutputs out =
            StepStateVariable(stateVariable_, stateVariableStates_[channel], input);
        switch (params_.type) {
        case FilterEffectType::LowPass:
            return out.low;
        case FilterEffectType::HighPass:
            return out.high;
        case FilterEffectType::BandPass:
            return out.band;
        case FilterEffectType::BandStop:
            return BandStopMix * out.high + (1.0 - BandStopMix) * out.low;
        }

        break;
    }
    case FilterEffectCircuit::Ladder: {
        const LadderOutputs out = StepLadder(ladder_, ladderStates_[channel], input);
        if (params_.type == FilterEffectType::HighPass) {
            return Mix(out, LadderHighPassMix);
        }

        return params_.type == FilterEffectType::BandPass ? Mix(out, LadderBandPassMix)
                                                          : out.taps[LadderStageCount];
    }
    }

    return input;
}

void FilterEffect::Process(const PlanarConstView& input, const PlanarConstView* key,
                           const PlanarView& output) noexcept {
    (void)key;
    ROCKS_ASSERT(input.channelCount == channels_ && output.channelCount == channels_ &&
                 input.frameCount == output.frameCount);
    for (uint32 channel = 0; channel < channels_; ++channel) {
        const float* source = input.channels[channel];
        float* target = output.channels[channel];
        for (uint32 frame = 0; frame < output.frameCount; ++frame) {
            target[frame] = static_cast<float>(Step(channel, source[frame]));
        }

        RecoverState(channel);
    }
}

void FilterEffect::RecoverState(uint32 channel) noexcept {
    // 비유한 입력 하나가 필터를 영구히 막지 않게 되돌린다.
    const StateVariableState& variable = stateVariableStates_[channel];
    bool finite = math::IsFinite(onePoleStates_[channel]) && math::IsFinite(variable.z1) &&
                  math::IsFinite(variable.z2);
    for (const double stage : ladderStates_[channel].stages) {
        finite = finite && math::IsFinite(stage);
    }

    if (!finite) {
        onePoleStates_[channel] = 0.0;
        stateVariableStates_[channel] = StateVariableState{};
        ladderStates_[channel] = LadderState{};
    }
}

void FilterEffect::Reset() noexcept {
    for (uint32 channel = 0; channel < MaxOutputChannels; ++channel) {
        onePoleStates_[channel] = 0.0;
        stateVariableStates_[channel] = StateVariableState{};
        ladderStates_[channel] = LadderState{};
    }
}

} // namespace rocks::audio
