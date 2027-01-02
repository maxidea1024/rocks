#include "SoundNodeList.h"

#include <Audio/Biquad.h>
#include <Audio/OnePoleFilter.h>
#include <Audio/SynthFilters.h>
#include <Core/Move.h>
#include <Platform/PlatformMath.h>

// 필터 노드다(Docs/Design/AudioSystem 3.57.39절 f6b1 — UE One-Pole LP·HP, Biquad, State Variable,
// Ladder, Convert Filter Q To Bandwidth). 매개변수는 블록마다 읽는다. 모두 mono다.
namespace rocks::soundgraph::nodes {

namespace {

constexpr float DefaultLowPassCutoff = 20000.0f;
constexpr float DefaultHighPassCutoff = 10.0f;
constexpr float DefaultBiquadBandwidth = 1.89997f;
constexpr float MinBiquadGainDb = -90.0f;
constexpr float MaxBiquadGainDb = 20.0f;
constexpr int32 LastBiquadType = static_cast<int32>(audio::BiquadTypeCount) - 1;
// Q → 대역폭 변환의 Q 하한(UE KINDA_SMALL_NUMBER)이다.
constexpr float MinFilterQ = 1.0e-4f;

float ClampFilterValue(float value, float low, float high) noexcept {
    return value < low ? low : (value > high ? high : value);
}

audio::PlanarView MonoView(float* samples, uint32 frames) noexcept {
    audio::PlanarView view;
    view.channelCount = 1;
    view.frameCount = frames;
    view.channels[0] = samples;
    return view;
}

// --- One-Pole LP·HP(블록 안 계수 선형 보간, bypass 없음 — UE 노드) ---

template <class Filter>
struct OnePoleNodeState {
    Filter filter;
    bool ready = false;
};

Result<void> DescribeOnePole(float defaultCutoff, SoundNodeLayout& layout) noexcept {
    layout.AddInput("In", SoundPinType::Audio);
    layout.AddInput("Cutoff Frequency", SoundPinType::Float, SoundValue::Float(defaultCutoff));
    layout.AddOutput("Out", SoundPinType::Audio);
    return Result<void>::Success();
}

Result<void> DescribeOnePoleLowPass(const SoundNodeSettings&, SoundNodeLayout& layout) noexcept {
    return DescribeOnePole(DefaultLowPassCutoff, layout);
}

Result<void> DescribeOnePoleHighPass(const SoundNodeSettings&, SoundNodeLayout& layout) noexcept {
    return DescribeOnePole(DefaultHighPassCutoff, layout);
}

template <class Filter>
usize OnePoleStateBytes(const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    return sizeof(OnePoleNodeState<Filter>);
}

template <class Filter>
void InitOnePole(void* state, const SoundNodeSettings&,
                 const SoundNodeEnvironment& environment) noexcept {
    OnePoleNodeState<Filter>& node = *ConstructAt<OnePoleNodeState<Filter>>(state);
    auto made = Filter::TryCreate(environment.mixRate, 1);
    node.ready = static_cast<bool>(made);
    if (made) {
        node.filter = made.Value();
    }
}

template <class Filter>
void ExecuteOnePole(void* state, const SoundNodeContext& context) noexcept {
    OnePoleNodeState<Filter>& node = *static_cast<OnePoleNodeState<Filter>*>(state);
    const float* in = context.AudioIn(0);
    float* out = context.AudioOut(0);
    for (uint32 frame = 0; frame < context.frames; ++frame) {
        out[frame] = in[frame];
    }

    if (!node.ready) {
        return;
    }

    const auto rate = static_cast<float>(context.environment->mixRate);
    (void)node.filter.SetCutoff(ClampFilterValue(context.FloatIn(1), 0.0f, rate), context.frames,
                                audio::OnePoleBypass::Never);
    node.filter.Process(MonoView(out, context.frames));
}

// --- Biquad(블록마다, 바뀐 때만 다시 계산 — UE) ---

Result<void> DescribeBiquad(const SoundNodeSettings&, SoundNodeLayout& layout) noexcept {
    layout.AddInput("In", SoundPinType::Audio);
    layout.AddInput("Cutoff Frequency", SoundPinType::Float,
                    SoundValue::Float(DefaultLowPassCutoff));
    layout.AddInput("Bandwidth", SoundPinType::Float, SoundValue::Float(DefaultBiquadBandwidth));
    layout.AddInput("Gain", SoundPinType::Float, SoundValue::Float(0.0f));
    layout.AddInput("Type", SoundPinType::Int,
                    SoundValue::Int(static_cast<int32>(audio::BiquadType::Lowpass)));
    layout.AddOutput("Out", SoundPinType::Audio);
    return Result<void>::Success();
}

usize BiquadStateBytes(const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    return sizeof(audio::Biquad);
}

void InitBiquad(void* state, const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    (void)ConstructAt<audio::Biquad>(state, 1u);
}

void ExecuteBiquad(void* state, const SoundNodeContext& context) noexcept {
    audio::Biquad& biquad = *static_cast<audio::Biquad*>(state);
    const auto rate = static_cast<float>(context.environment->mixRate);
    int32 type = context.IntIn(4);
    type = type < 0 ? 0 : (type > LastBiquadType ? LastBiquadType : type);
    const float bandwidth = context.FloatIn(2) > 0.0f ? context.FloatIn(2) : 0.0f;
    biquad.SetParameters(static_cast<audio::BiquadType>(type), context.environment->mixRate,
                         ClampFilterValue(context.FloatIn(1), 0.0f, rate * 0.5f), bandwidth,
                         ClampFilterValue(context.FloatIn(3), MinBiquadGainDb, MaxBiquadGainDb));
    const float* in = context.AudioIn(0);
    float* out = context.AudioOut(0);
    for (uint32 frame = 0; frame < context.frames; ++frame) {
        out[frame] = in[frame];
    }

    biquad.Process(MonoView(out, context.frames));
}

// SVF·Ladder의 핀 값 → G와 공명이다.
double FilterPinGain(float cutoff, double rate) noexcept {
    return audio::SynthFilterGain(ClampFilterValue(cutoff, 0.0f, static_cast<float>(rate * 0.5)),
                                  rate);
}

double FilterPinResonance(float resonance) noexcept {
    return ClampFilterValue(resonance, static_cast<float>(audio::SynthFilterMinResonance),
                            static_cast<float>(audio::SynthFilterMaxResonance));
}

// --- State Variable Filter(UE FStateVariableFilter — band-pass 포화) ---

Result<void> DescribeSvf(const SoundNodeSettings&, SoundNodeLayout& layout) noexcept {
    layout.AddInput("In", SoundPinType::Audio);
    layout.AddInput("Cutoff Frequency", SoundPinType::Float,
                    SoundValue::Float(DefaultLowPassCutoff));
    layout.AddInput("Resonance", SoundPinType::Float, SoundValue::Float(0.0f));
    layout.AddInput("Band Stop Control", SoundPinType::Float, SoundValue::Float(0.0f));
    layout.AddOutput("Low Pass Filter", SoundPinType::Audio);
    layout.AddOutput("High Pass Filter", SoundPinType::Audio);
    layout.AddOutput("Band Pass", SoundPinType::Audio);
    layout.AddOutput("Band Stop", SoundPinType::Audio);
    return Result<void>::Success();
}

usize SvfStateBytes(const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    return sizeof(audio::StateVariableState);
}

void InitSvf(void* state, const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    (void)ConstructAt<audio::StateVariableState>(state);
}

void ExecuteSvf(void* state, const SoundNodeContext& context) noexcept {
    audio::StateVariableState& svf = *static_cast<audio::StateVariableState*>(state);
    const double rate = static_cast<double>(context.environment->mixRate);
    const audio::StateVariableCoefficients coefficients = audio::MakeStateVariable(
        FilterPinGain(context.FloatIn(1), rate), FilterPinResonance(context.FloatIn(2)));
    const double bandStop = ClampFilterValue(context.FloatIn(3), 0.0f, 1.0f);
    const float* in = context.AudioIn(0);
    float* low = context.AudioOut(0);
    float* high = context.AudioOut(1);
    float* band = context.AudioOut(2);
    float* stop = context.AudioOut(3);
    for (uint32 frame = 0; frame < context.frames; ++frame) {
        const audio::StateVariableOutputs out =
            audio::StepStateVariable(coefficients, svf, in[frame]);
        low[frame] = static_cast<float>(out.low);
        high[frame] = static_cast<float>(out.high);
        band[frame] = static_cast<float>(out.band);
        stop[frame] = static_cast<float>(bandStop * out.high + (1.0 - bandStop) * out.low);
    }
}

// --- Ladder Filter(4극 ZDF Moog — UE FLadderFilter) ---

Result<void> DescribeLadder(const SoundNodeSettings&, SoundNodeLayout& layout) noexcept {
    layout.AddInput("In", SoundPinType::Audio);
    layout.AddInput("Cutoff Frequency", SoundPinType::Float,
                    SoundValue::Float(DefaultLowPassCutoff));
    layout.AddInput("Resonance", SoundPinType::Float, SoundValue::Float(1.0f));
    layout.AddOutput("Out", SoundPinType::Audio);
    return Result<void>::Success();
}

usize LadderStateBytes(const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    return sizeof(audio::LadderState);
}

void InitLadder(void* state, const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    (void)ConstructAt<audio::LadderState>(state);
}

void ExecuteLadder(void* state, const SoundNodeContext& context) noexcept {
    audio::LadderState& ladder = *static_cast<audio::LadderState*>(state);
    const double rate = static_cast<double>(context.environment->mixRate);
    const audio::LadderCoefficients coefficients = audio::MakeLadder(
        FilterPinGain(context.FloatIn(1), rate), FilterPinResonance(context.FloatIn(2)));
    const float* in = context.AudioIn(0);
    float* out = context.AudioOut(0);
    for (uint32 frame = 0; frame < context.frames; ++frame) {
        out[frame] = static_cast<float>(
            audio::StepLadder(coefficients, ladder, in[frame]).taps[audio::LadderStageCount]);
    }
}

// --- Convert Filter Q To Bandwidth ---

Result<void> DescribeQToBandwidth(const SoundNodeSettings&, SoundNodeLayout& layout) noexcept {
    layout.AddInput("Q", SoundPinType::Float, SoundValue::Float(1.0f));
    layout.AddOutput("Bandwidth", SoundPinType::Float);
    return Result<void>::Success();
}

usize NoFilterState(const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    return 0;
}

void NoFilterInit(void*, const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
}

void ExecuteQToBandwidth(void*, const SoundNodeContext& context) noexcept {
    const double q = context.FloatIn(0) > MinFilterQ ? context.FloatIn(0) : MinFilterQ;
    const double inverse = 1.0 / q;
    context.FloatOut(0) = static_cast<float>(
        2.0 * platform::PlatformMath::Log2(
                  0.5 * (inverse + platform::PlatformMath::Sqrt(inverse * inverse + 4.0))));
}

} // namespace

const SoundNodeType OnePoleLowPassNode{"Sound.OnePoleLowPass",
                                       1,
                                       &DescribeOnePoleLowPass,
                                       &OnePoleStateBytes<audio::OnePoleLowPass>,
                                       &InitOnePole<audio::OnePoleLowPass>,
                                       &ExecuteOnePole<audio::OnePoleLowPass>,
                                       &CopySoundNodeState};

const SoundNodeType OnePoleHighPassNode{"Sound.OnePoleHighPass",
                                        1,
                                        &DescribeOnePoleHighPass,
                                        &OnePoleStateBytes<audio::OnePoleHighPass>,
                                        &InitOnePole<audio::OnePoleHighPass>,
                                        &ExecuteOnePole<audio::OnePoleHighPass>,
                                        &CopySoundNodeState};

const SoundNodeType BiquadFilterNode{"Sound.BiquadFilter", 1,           &DescribeBiquad,
                                     &BiquadStateBytes,    &InitBiquad, &ExecuteBiquad,
                                     &CopySoundNodeState};

const SoundNodeType StateVariableFilterNode{
    "Sound.StateVariableFilter", 1, &DescribeSvf, &SvfStateBytes, &InitSvf, &ExecuteSvf,
    &CopySoundNodeState};

const SoundNodeType LadderFilterNode{"Sound.LadderFilter", 1,           &DescribeLadder,
                                     &LadderStateBytes,    &InitLadder, &ExecuteLadder,
                                     &CopySoundNodeState};

const SoundNodeType QToBandwidthNode{"Sound.QToBandwidth",  1,
                                     &DescribeQToBandwidth, &NoFilterState,
                                     &NoFilterInit,         &ExecuteQToBandwidth,
                                     &CopySoundNodeState};

} // namespace rocks::soundgraph::nodes
