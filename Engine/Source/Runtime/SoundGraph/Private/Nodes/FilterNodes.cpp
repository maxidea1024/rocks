#include "OscillatorShapes.h"
#include "SoundNodeList.h"

#include <Audio/Biquad.h>
#include <Audio/OnePoleFilter.h>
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
// UE IFilter가 차단 주파수를 두 번 자른 결과(SVF·Ladder)다: [80 Hz, 0.9 × Nyquist].
constexpr double FilterMinCutoff = 80.0;
constexpr double FilterNyquistRatio = 0.9;
// SVF: Q′ = lerp(0.5, 25, (clamp(Res, 1, 10) − 1)/9)(UE FStateVariableFilter::Update).
constexpr double SvfMinQ = 0.5;
constexpr double SvfMaxQ = 25.0;
constexpr double ResonanceMin = 1.0;
constexpr double ResonanceMax = 10.0;
// Ladder: K = 3.88(Q − 1)/9 + 0.1(UE FLadderFilter::SetQ).
constexpr double LadderKScale = 3.88;
constexpr double LadderKFloor = 0.1;
constexpr uint32 LadderStages = 4;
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

// SVF·Ladder 차단 주파수 → G(정확한 tan — UE는 FastTan 근사)다.
double FilterWarpedGain(double cutoff, double rate) noexcept {
    const double high = FilterNyquistRatio * rate * 0.5;
    cutoff = cutoff < FilterMinCutoff ? FilterMinCutoff : (cutoff > high ? high : cutoff);
    return platform::PlatformMath::Tan(OscPi * cutoff / rate);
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

// --- State Variable Filter(UE FStateVariableFilter — band-pass 포화) ---

struct SvfState {
    double z1 = 0.0;
    double z2 = 0.0;
};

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
    return sizeof(SvfState);
}

void InitSvf(void* state, const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    (void)ConstructAt<SvfState>(state);
}

void ExecuteSvf(void* state, const SoundNodeContext& context) noexcept {
    SvfState& svf = *static_cast<SvfState*>(state);
    const double rate = static_cast<double>(context.environment->mixRate);
    const double gain = FilterWarpedGain(
        ClampFilterValue(context.FloatIn(1), 0.0f, static_cast<float>(rate * 0.5)), rate);
    const double resonance =
        ClampFilterValue(ClampFilterValue(context.FloatIn(2), 0.0f, 10.0f),
                         static_cast<float>(ResonanceMin), static_cast<float>(ResonanceMax));
    const double q =
        SvfMinQ + (SvfMaxQ - SvfMinQ) * (resonance - ResonanceMin) / (ResonanceMax - ResonanceMin);
    const double damp = 0.5 / q;
    const double inputScale = 1.0 / (1.0 + 2.0 * damp * gain + gain * gain);
    const double feedback = 2.0 * damp + gain;
    const double bandStop = ClampFilterValue(context.FloatIn(3), 0.0f, 1.0f);
    const float* in = context.AudioIn(0);
    float* low = context.AudioOut(0);
    float* high = context.AudioOut(1);
    float* band = context.AudioOut(2);
    float* stop = context.AudioOut(3);
    for (uint32 frame = 0; frame < context.frames; ++frame) {
        const double highPass = inputScale * (in[frame] - feedback * svf.z1 - svf.z2);
        const double bandPass = OscFastTanh(gain * highPass + svf.z1);
        const double lowPass = gain * bandPass + svf.z2;
        svf.z1 = gain * highPass + bandPass;
        svf.z2 = gain * bandPass + lowPass;
        low[frame] = static_cast<float>(lowPass);
        high[frame] = static_cast<float>(highPass);
        band[frame] = static_cast<float>(bandPass);
        stop[frame] = static_cast<float>(bandStop * highPass + (1.0 - bandStop) * lowPass);
    }
}

// --- Ladder Filter(4극 ZDF Moog — UE FLadderFilter) ---

struct LadderState {
    double stages[LadderStages] = {};
};

Result<void> DescribeLadder(const SoundNodeSettings&, SoundNodeLayout& layout) noexcept {
    layout.AddInput("In", SoundPinType::Audio);
    layout.AddInput("Cutoff Frequency", SoundPinType::Float,
                    SoundValue::Float(DefaultLowPassCutoff));
    layout.AddInput("Resonance", SoundPinType::Float, SoundValue::Float(1.0f));
    layout.AddOutput("Out", SoundPinType::Audio);
    return Result<void>::Success();
}

usize LadderStateBytes(const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    return sizeof(LadderState);
}

void InitLadder(void* state, const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    (void)ConstructAt<LadderState>(state);
}

void ExecuteLadder(void* state, const SoundNodeContext& context) noexcept {
    LadderState& ladder = *static_cast<LadderState*>(state);
    const double rate = static_cast<double>(context.environment->mixRate);
    const double gain = FilterWarpedGain(
        ClampFilterValue(context.FloatIn(1), 0.0f, static_cast<float>(rate * 0.5)), rate);
    const double q = ClampFilterValue(context.FloatIn(2), static_cast<float>(ResonanceMin),
                                      static_cast<float>(ResonanceMax));
    const double k =
        LadderKScale * (q - ResonanceMin) / (ResonanceMax - ResonanceMin) + LadderKFloor;
    const double feedForward = gain / (1.0 + gain);
    const double gamma = feedForward * feedForward * feedForward * feedForward;
    const double alpha = 1.0 / (1.0 + k * gamma);
    const double scale = 1.0 / (1.0 + feedForward);
    const double beta[LadderStages] = {feedForward * feedForward * feedForward * scale,
                                       feedForward * feedForward * scale, feedForward * scale,
                                       scale};
    const float* in = context.AudioIn(0);
    float* out = context.AudioOut(0);
    for (uint32 frame = 0; frame < context.frames; ++frame) {
        double sigma = 0.0;
        for (uint32 stage = 0; stage < LadderStages; ++stage) {
            sigma += ladder.stages[stage] * beta[stage];
        }

        double value = OscFastTanh((in[frame] - k * sigma) * alpha);
        // 1극 TPT 저역 넷(계수 Ff)이다.
        for (double& stage : ladder.stages) {
            const double v = (value - stage) * feedForward;
            const double lowPass = v + stage;
            stage = lowPass + v;
            value = lowPass;
        }

        out[frame] = static_cast<float>(value);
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
