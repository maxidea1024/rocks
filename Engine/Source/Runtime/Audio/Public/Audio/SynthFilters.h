#pragma once

#include <Audio/OscillatorShapes.h>
#include <Base/Types.h>
#include <Platform/PlatformMath.h>

// 가상 아날로그 필터의 식이다(Docs/Design/AudioSystem 3.57.39·3.72.4절 — UE
// FStateVariableFilter·FLadderFilter·FOnePoleFilter). SoundGraph의 필터 노드와 소리 효과 Filter가
// 함께 쓴다. 한 채널의 상태만 다루고 표본마다 부른다. 할당하지 않는다.
//
// 사용 예:
//   const double gain = SynthFilterGain(800.0, 48000.0);
//   const StateVariableCoefficients c = MakeStateVariable(gain, 2.0);
//   StateVariableState state;
//   const float low = static_cast<float>(StepStateVariable(c, state, in).low);
namespace rocks::audio {

// UE IFilter가 차단 주파수를 두 번 자른 결과다: [80 Hz, 0.9 × Nyquist].
inline constexpr double SynthFilterMinCutoff = 80.0;
inline constexpr double SynthFilterNyquistRatio = 0.9;
// 공명(Q) 범위다(UE — 밖은 자른다).
inline constexpr double SynthFilterMinResonance = 1.0;
inline constexpr double SynthFilterMaxResonance = 10.0;
// state variable: Q′ = lerp(0.5, 25, (Q − 1)/9)(UE FStateVariableFilter::Update).
inline constexpr double StateVariableMinQ = 0.5;
inline constexpr double StateVariableMaxQ = 25.0;
// ladder: K = 3.88(Q − 1)/9 + 0.1(UE FLadderFilter::SetQ).
inline constexpr double LadderFeedbackScale = 3.88;
inline constexpr double LadderFeedbackFloor = 0.1;
inline constexpr uint32 LadderStageCount = 4;

// 차단 주파수 → G(정확한 tan — UE는 FastTan 근사)다.
inline double SynthFilterGain(double cutoff, double rate) noexcept {
    const double high = SynthFilterNyquistRatio * rate * 0.5;
    cutoff = cutoff < SynthFilterMinCutoff ? SynthFilterMinCutoff : (cutoff > high ? high : cutoff);
    return platform::PlatformMath::Tan(OscPi * cutoff / rate);
}

// --- state variable(band-pass에 포화가 있다) ---

struct StateVariableCoefficients {
    double gain = 0.0;
    double inputScale = 1.0;
    double feedback = 0.0;
};

struct StateVariableState {
    double z1 = 0.0;
    double z2 = 0.0;
};

struct StateVariableOutputs {
    double low = 0.0;
    double high = 0.0;
    double band = 0.0;
};

// resonance는 [SynthFilterMinResonance, SynthFilterMaxResonance]로 잘라 넘긴다.
inline StateVariableCoefficients MakeStateVariable(double gain, double resonance) noexcept {
    const double q = StateVariableMinQ + (StateVariableMaxQ - StateVariableMinQ) *
                                             (resonance - SynthFilterMinResonance) /
                                             (SynthFilterMaxResonance - SynthFilterMinResonance);
    const double damp = 0.5 / q;
    StateVariableCoefficients coefficients;
    coefficients.gain = gain;
    coefficients.inputScale = 1.0 / (1.0 + 2.0 * damp * gain + gain * gain);
    coefficients.feedback = 2.0 * damp + gain;
    return coefficients;
}

inline StateVariableOutputs StepStateVariable(const StateVariableCoefficients& c,
                                              StateVariableState& state, double input) noexcept {
    StateVariableOutputs out;
    out.high = c.inputScale * (input - c.feedback * state.z1 - state.z2);
    out.band = OscFastTanh(c.gain * out.high + state.z1);
    out.low = c.gain * out.band + state.z2;
    state.z1 = c.gain * out.high + out.band;
    state.z2 = c.gain * out.band + out.low;
    return out;
}

// --- 1극(TPT) ---

// G → 계수다(high-pass = 입력 − low-pass).
inline double OnePoleFeedForward(double gain) noexcept {
    return gain / (1.0 + gain);
}

inline double StepOnePole(double feedForward, double& state, double input) noexcept {
    const double v = (input - state) * feedForward;
    const double lowPass = v + state;
    state = lowPass + v;
    return lowPass;
}

// --- ladder(4극 ZDF Moog) ---

struct LadderCoefficients {
    double feedback = 0.0;
    double feedForward = 0.0;
    double alpha = 1.0;
    double beta[LadderStageCount] = {};
};

struct LadderState {
    double stages[LadderStageCount] = {};
};

// 포화를 지난 입력(taps[0])과 1극마다의 출력이다. low-pass는 taps[4]다.
struct LadderOutputs {
    double taps[LadderStageCount + 1] = {};
};

// resonance는 [SynthFilterMinResonance, SynthFilterMaxResonance]로 잘라 넘긴다.
inline LadderCoefficients MakeLadder(double gain, double resonance) noexcept {
    LadderCoefficients coefficients;
    coefficients.feedback = LadderFeedbackScale * (resonance - SynthFilterMinResonance) /
                                (SynthFilterMaxResonance - SynthFilterMinResonance) +
                            LadderFeedbackFloor;
    const double feedForward = OnePoleFeedForward(gain);
    const double gamma = feedForward * feedForward * feedForward * feedForward;
    const double scale = 1.0 / (1.0 + feedForward);
    coefficients.feedForward = feedForward;
    coefficients.alpha = 1.0 / (1.0 + coefficients.feedback * gamma);
    coefficients.beta[0] = feedForward * feedForward * feedForward * scale;
    coefficients.beta[1] = feedForward * feedForward * scale;
    coefficients.beta[2] = feedForward * scale;
    coefficients.beta[3] = scale;
    return coefficients;
}

inline LadderOutputs StepLadder(const LadderCoefficients& c, LadderState& state,
                                double input) noexcept {
    double sigma = 0.0;
    for (uint32 stage = 0; stage < LadderStageCount; ++stage) {
        sigma += state.stages[stage] * c.beta[stage];
    }

    LadderOutputs out;
    out.taps[0] = OscFastTanh((input - c.feedback * sigma) * c.alpha);
    for (uint32 stage = 0; stage < LadderStageCount; ++stage) {
        out.taps[stage + 1] = StepOnePole(c.feedForward, state.stages[stage], out.taps[stage]);
    }

    return out;
}

} // namespace rocks::audio
