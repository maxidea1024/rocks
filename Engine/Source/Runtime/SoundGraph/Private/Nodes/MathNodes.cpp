#include "SoundNodeList.h"
#include "SoundNodeValues.h"

#include <Core/Move.h>
#include <Platform/PlatformMath.h>

// 수학·혼합 노드 묶음이다(Docs/Design/AudioSystem 3.57.24절 f5b, UE MetasoundMathNodes·Abs·Min·Max·
// Clamp·MapRange·Crossfade·SwitchAndRamp·StereoPanner). Audio 변형은 표본마다, 값 변형은
// 블록마다다.
namespace rocks::soundgraph::nodes {

namespace {

constexpr uint32 MaxCrossfadeInputs = 8;
constexpr uint32 MinCrossfadeInputs = 2;
// UE SMALL_NUMBER(Log 입력 하한·Map Range 0 나눔 판정)다.
constexpr double MathSmallNumber = 1.0e-8;
constexpr int32 DefaultMapRangeIntMax = 100;
constexpr double DefaultSwitchRampSeconds = 0.01;
constexpr double HalfPi = 1.5707963267948966;

constexpr StringView CrossfadeInNames[MaxCrossfadeInputs] = {"In 0", "In 1", "In 2", "In 3",
                                                             "In 4", "In 5", "In 6", "In 7"};

// 수학 연산이다(설정 ints[0]).
enum class MathOperation : int32 {
    Add = 0,
    Subtract = 1,
    Multiply = 2,
    Divide = 3,
    Modulo = 4,
    Power = 5,
    Log = 6
};

// UE 등록 변형만 받는다(왼쪽 타입 = 출력 타입, 오른쪽 타입).
bool IsMathVariant(MathOperation operation, SoundPinType left, SoundPinType right) noexcept {
    const bool same = left == right;
    switch (operation) {
    case MathOperation::Add:
        return (same && (left == SoundPinType::Float || left == SoundPinType::Int ||
                         left == SoundPinType::Time || left == SoundPinType::Audio)) ||
               (left == SoundPinType::Audio && right == SoundPinType::Float);
    case MathOperation::Subtract:
        return same && (left == SoundPinType::Float || left == SoundPinType::Int ||
                        left == SoundPinType::Time || left == SoundPinType::Audio);
    case MathOperation::Multiply:
        return (same && (left == SoundPinType::Float || left == SoundPinType::Int ||
                         left == SoundPinType::Audio)) ||
               (left == SoundPinType::Time && right == SoundPinType::Float);
    case MathOperation::Divide:
        return (same && (left == SoundPinType::Float || left == SoundPinType::Int)) ||
               (left == SoundPinType::Time && right == SoundPinType::Float);
    case MathOperation::Modulo:
        return same && left == SoundPinType::Int;
    case MathOperation::Power:
    case MathOperation::Log:
        return same && left == SoundPinType::Float;
    }

    return false;
}

SoundValue MathDefault(MathOperation operation, SoundPinType type) noexcept {
    // UE: 더하기·빼기·거듭제곱·로그 0, 곱하기·나누기·나머지 1(Time은 1 s).
    const bool one = operation == MathOperation::Multiply || operation == MathOperation::Divide ||
                     operation == MathOperation::Modulo;
    switch (type) {
    case SoundPinType::Int:
        return SoundValue::Int(one ? 1 : 0);
    case SoundPinType::Time:
        return SoundValue::Time(one ? 1.0 : 0.0);
    default:
        return SoundValue::Float(one ? 1.0f : 0.0f);
    }
}

Result<void> DescribeMath(const SoundNodeSettings& settings, SoundNodeLayout& layout) noexcept {
    const auto operation = static_cast<MathOperation>(settings.ints[0]);
    const auto left = static_cast<SoundPinType>(settings.ints[1]);
    const auto right = static_cast<SoundPinType>(settings.ints[2]);
    if (settings.ints[0] < 0 || settings.ints[0] > static_cast<int32>(MathOperation::Log) ||
        !IsMathVariant(operation, left, right)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    layout.AddInput("A", left, MathDefault(operation, left));
    layout.AddInput("B", right, MathDefault(operation, right));
    layout.AddOutput("Out", left);
    return Result<void>::Success();
}

// 값 하나의 연산이다(UE: 0 나눔·0 나머지는 왼쪽 그대로, 로그는 왼쪽이 밑 — 두 입력 ≥ 1e−8).
double ApplyMath(MathOperation operation, double left, double right, bool integer) noexcept {
    switch (operation) {
    case MathOperation::Subtract:
        return left - right;
    case MathOperation::Multiply:
        return left * right;
    case MathOperation::Divide:
        if (right == 0.0) {
            return left;
        }

        return integer ? static_cast<double>(static_cast<int64>(left) / static_cast<int64>(right))
                       : left / right;
    case MathOperation::Modulo: {
        if (right == 0.0) {
            return left;
        }

        // C++ %와 같이 나뉘는 수의 부호다.
        return static_cast<double>(static_cast<int64>(left) % static_cast<int64>(right));
    }
    case MathOperation::Power:
        return platform::PlatformMath::Pow(left, right);
    case MathOperation::Log: {
        const double base = left > MathSmallNumber ? left : MathSmallNumber;
        const double value = right > MathSmallNumber ? right : MathSmallNumber;
        return platform::PlatformMath::Log(value) / platform::PlatformMath::Log(base);
    }
    default:
        return left + right;
    }
}

void ExecuteMath(void*, const SoundNodeContext& context) noexcept {
    const auto operation = static_cast<MathOperation>(context.settings->ints[0]);
    const auto left = static_cast<SoundPinType>(context.settings->ints[1]);
    const auto right = static_cast<SoundPinType>(context.settings->ints[2]);
    if (left != SoundPinType::Audio) {
        WriteScalar(context, 0, left,
                    ApplyMath(operation, ReadScalar(context, 0, left),
                              ReadScalar(context, 1, right), left == SoundPinType::Int));
        return;
    }

    const float* a = context.AudioIn(0);
    float* out = context.AudioOut(0);
    if (right == SoundPinType::Float) {
        // Audio + Float는 블록 상수(DC)를 더한다(UE — 매끄럽게 하지 않는다).
        const float offset = context.FloatIn(1);
        for (uint32 frame = 0; frame < context.frames; ++frame) {
            out[frame] = a[frame] + offset;
        }

        return;
    }

    const float* b = context.AudioIn(1);
    for (uint32 frame = 0; frame < context.frames; ++frame) {
        out[frame] = static_cast<float>(ApplyMath(operation, static_cast<double>(a[frame]),
                                                  static_cast<double>(b[frame]), false));
    }
}

// --- Abs·Min·Max·Clamp(Int·Float·Audio, Abs는 Time도) ---

bool IsRangeType(SoundPinType type) noexcept {
    return type == SoundPinType::Int || type == SoundPinType::Float || type == SoundPinType::Audio;
}

Result<void> DescribeAbs(const SoundNodeSettings& settings, SoundNodeLayout& layout) noexcept {
    const auto type = static_cast<SoundPinType>(settings.ints[0]);
    if (!IsRangeType(type) && type != SoundPinType::Time) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    layout.AddInput("Input", type);
    layout.AddOutput("Value", type);
    return Result<void>::Success();
}

void ExecuteAbs(void*, const SoundNodeContext& context) noexcept {
    const auto type = static_cast<SoundPinType>(context.settings->ints[0]);
    if (type == SoundPinType::Audio) {
        const float* in = context.AudioIn(0);
        float* out = context.AudioOut(0);
        for (uint32 frame = 0; frame < context.frames; ++frame) {
            out[frame] = platform::PlatformMath::Abs(in[frame]);
        }

        return;
    }

    WriteScalar(context, 0, type, platform::PlatformMath::Abs(ReadScalar(context, 0, type)));
}

Result<void> DescribeMinMax(const SoundNodeSettings& settings, SoundNodeLayout& layout) noexcept {
    const auto type = static_cast<SoundPinType>(settings.ints[0]);
    if (!IsRangeType(type)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    layout.AddInput("A", type);
    layout.AddInput("B", type);
    layout.AddOutput("Value", type);
    return Result<void>::Success();
}

template <bool Minimum>
void ExecuteMinMax(void*, const SoundNodeContext& context) noexcept {
    const auto type = static_cast<SoundPinType>(context.settings->ints[0]);
    const auto pick = [](double a, double b) noexcept {
        return Minimum ? (a < b ? a : b) : (a > b ? a : b);
    };
    if (type == SoundPinType::Audio) {
        const float* a = context.AudioIn(0);
        const float* b = context.AudioIn(1);
        float* out = context.AudioOut(0);
        for (uint32 frame = 0; frame < context.frames; ++frame) {
            out[frame] = static_cast<float>(pick(a[frame], b[frame]));
        }

        return;
    }

    WriteScalar(context, 0, type, pick(ReadScalar(context, 0, type), ReadScalar(context, 1, type)));
}

Result<void> DescribeClamp(const SoundNodeSettings& settings, SoundNodeLayout& layout) noexcept {
    const auto type = static_cast<SoundPinType>(settings.ints[0]);
    if (!IsRangeType(type)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    layout.AddInput("In", type);
    layout.AddInput("Min", type);
    layout.AddInput("Max", type);
    layout.AddOutput("Value", type);
    return Result<void>::Success();
}

// UE FMath::Clamp다(min > max여도 바꾸지 않는다: x < min이면 min, 아니면 x < max ? x : max).
double ClampValue(double value, double minimum, double maximum) noexcept {
    return value < minimum ? minimum : (value < maximum ? value : maximum);
}

void ExecuteClamp(void*, const SoundNodeContext& context) noexcept {
    const auto type = static_cast<SoundPinType>(context.settings->ints[0]);
    if (type == SoundPinType::Audio) {
        // Audio 변형의 Min·Max도 Audio(표본마다)다(UE와 같다).
        const float* in = context.AudioIn(0);
        const float* minimum = context.AudioIn(1);
        const float* maximum = context.AudioIn(2);
        float* out = context.AudioOut(0);
        for (uint32 frame = 0; frame < context.frames; ++frame) {
            out[frame] = static_cast<float>(ClampValue(in[frame], minimum[frame], maximum[frame]));
        }

        return;
    }

    WriteScalar(context, 0, type,
                ClampValue(ReadScalar(context, 0, type), ReadScalar(context, 1, type),
                           ReadScalar(context, 2, type)));
}

// --- Map Range(Int·Float·Audio) ---

Result<void> DescribeMapRange(const SoundNodeSettings& settings, SoundNodeLayout& layout) noexcept {
    const auto type = static_cast<SoundPinType>(settings.ints[0]);
    switch (type) {
    case SoundPinType::Int:
        layout.AddInput("In", type);
        layout.AddInput("In Range A", type, SoundValue::Int(0));
        layout.AddInput("In Range B", type, SoundValue::Int(DefaultMapRangeIntMax));
        layout.AddInput("Out Range A", type, SoundValue::Int(0));
        layout.AddInput("Out Range B", type, SoundValue::Int(DefaultMapRangeIntMax));
        break;
    case SoundPinType::Float:
        layout.AddInput("In", type);
        layout.AddInput("In Range A", type, SoundValue::Float(0.0f));
        layout.AddInput("In Range B", type, SoundValue::Float(1.0f));
        layout.AddInput("Out Range A", type, SoundValue::Float(0.0f));
        layout.AddInput("Out Range B", type, SoundValue::Float(1.0f));
        break;
    case SoundPinType::Audio:
        // Audio 변형의 범위는 Float다(UE).
        layout.AddInput("In", type);
        layout.AddInput("In Range A", SoundPinType::Float, SoundValue::Float(-1.0f));
        layout.AddInput("In Range B", SoundPinType::Float, SoundValue::Float(1.0f));
        layout.AddInput("Out Range A", SoundPinType::Float, SoundValue::Float(-1.0f));
        layout.AddInput("Out Range B", SoundPinType::Float, SoundValue::Float(1.0f));
        break;
    default:
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    layout.AddInput("Clamped", SoundPinType::Bool, SoundValue::Bool(true));
    layout.AddOutput("Out Value", type);
    return Result<void>::Success();
}

// UE GetMappedRangeValue(Clamped)다: 비율 = (v − inA) ÷ (inB − inA)(나눔 수가 거의 0이면 v ≥ inB ?
// 1 : 0), clamped면 [0, 1]로 자르고 outA + 비율 × (outB − outA).
double MapRangeValue(double value, double inA, double inB, double outA, double outB,
                     bool clamped) noexcept {
    const double divisor = inB - inA;
    double ratio = platform::PlatformMath::Abs(divisor) <= MathSmallNumber
                       ? (value >= inB ? 1.0 : 0.0)
                       : (value - inA) / divisor;
    if (clamped) {
        ratio = ratio < 0.0 ? 0.0 : (ratio > 1.0 ? 1.0 : ratio);
    }

    return outA + ratio * (outB - outA);
}

void ExecuteMapRange(void*, const SoundNodeContext& context) noexcept {
    const auto type = static_cast<SoundPinType>(context.settings->ints[0]);
    const SoundPinType range = type == SoundPinType::Audio ? SoundPinType::Float : type;
    const double inA = ReadScalar(context, 1, range);
    const double inB = ReadScalar(context, 2, range);
    const double outA = ReadScalar(context, 3, range);
    const double outB = ReadScalar(context, 4, range);
    // UE Audio 변형은 Clamped를 무시하고 늘 자른다 — Rocks는 핀대로 한다(3.57.26절).
    const bool clamped = context.BoolIn(5);
    if (type == SoundPinType::Audio) {
        const float* in = context.AudioIn(0);
        float* out = context.AudioOut(0);
        for (uint32 frame = 0; frame < context.frames; ++frame) {
            out[frame] =
                static_cast<float>(MapRangeValue(in[frame], inA, inB, outA, outB, clamped));
        }

        return;
    }

    // Int는 float로 계산하고 0 쪽으로 버린다(UE).
    WriteScalar(context, 0, type,
                MapRangeValue(ReadScalar(context, 0, type), inA, inB, outA, outB, clamped));
}

// --- Crossfade(Float·Audio × 입력 2–8 — 선형) ---

struct CrossfadeState {
    float previousGains[MaxCrossfadeInputs] = {};
    bool mixing[MaxCrossfadeInputs] = {};
};

Result<void> DescribeCrossfade(const SoundNodeSettings& settings,
                               SoundNodeLayout& layout) noexcept {
    const auto type = static_cast<SoundPinType>(settings.ints[0]);
    if ((type != SoundPinType::Float && type != SoundPinType::Audio) ||
        settings.ints[1] < static_cast<int32>(MinCrossfadeInputs) ||
        settings.ints[1] > static_cast<int32>(MaxCrossfadeInputs)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    layout.AddInput("Crossfade Value", SoundPinType::Float, SoundValue::Float(0.0f));
    for (int32 input = 0; input < settings.ints[1]; ++input) {
        layout.AddInput(CrossfadeInNames[input], type);
    }

    layout.AddOutput("Out", type);
    return Result<void>::Success();
}

usize CrossfadeStateBytes(const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    return sizeof(CrossfadeState);
}

void InitCrossfade(void* state, const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    (void)ConstructAt<CrossfadeState>(state);
}

void ExecuteCrossfade(void* state, const SoundNodeContext& context) noexcept {
    CrossfadeState& crossfade = *static_cast<CrossfadeState*>(state);
    const auto type = static_cast<SoundPinType>(context.settings->ints[0]);
    const auto inputs = static_cast<uint32>(context.settings->ints[1]);
    const auto last = static_cast<double>(inputs - 1);
    double value = static_cast<double>(context.FloatIn(0));
    value = value < 0.0 ? 0.0 : (value > last ? last : value);
    const auto indexA = static_cast<uint32>(platform::PlatformMath::Floor(value));
    const uint32 indexB = indexA + 1 < inputs ? indexA + 1 : inputs - 1;
    const auto alpha = static_cast<float>(value - static_cast<double>(indexA));
    if (type == SoundPinType::Float) {
        const float a = context.FloatIn(1 + indexA);
        const float b = context.FloatIn(1 + indexB);
        context.FloatOut(0) = a + (b - a) * alpha;
        return;
    }

    // Audio: 고른 두 입력의 이득을 앞 블록 이득에서 블록 동안 선형으로 옮긴다(빠진 입력은 한 블록
    // 동안 0으로 — UE와 같다, 첫 블록은 0에서 시작한다).
    float* out = context.AudioOut(0);
    for (uint32 frame = 0; frame < context.frames; ++frame) {
        out[frame] = 0.0f;
    }

    const float step = 1.0f / static_cast<float>(context.frames);
    for (uint32 input = 0; input < inputs; ++input) {
        const float target = input == indexA ? 1.0f - alpha : (input == indexB ? alpha : 0.0f);
        const float start = crossfade.previousGains[input];
        if (target == 0.0f && start == 0.0f) {
            continue;
        }

        const float* in = context.AudioIn(1 + input);
        for (uint32 frame = 0; frame < context.frames; ++frame) {
            const float gain = start + (target - start) * static_cast<float>(frame) * step;
            out[frame] += in[frame] * gain;
        }

        crossfade.previousGains[input] = target;
    }
}

// --- Switch And Ramp(trigger frame의 불연속을 선형으로 줄인다) ---

struct SwitchRampState {
    float lastOutput = 0.0f;
    float discontinuity = 0.0f;
    uint32 rampTotal = 0;
    uint32 rampDone = 0;
};

Result<void> DescribeSwitchAndRamp(const SoundNodeSettings&, SoundNodeLayout& layout) noexcept {
    layout.AddInput("Trigger", SoundPinType::Trigger);
    layout.AddInput("In Audio", SoundPinType::Audio);
    layout.AddInput("Smooth Time", SoundPinType::Time, SoundValue::Time(DefaultSwitchRampSeconds));
    layout.AddOutput("Out Audio", SoundPinType::Audio);
    return Result<void>::Success();
}

usize SwitchRampStateBytes(const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    return sizeof(SwitchRampState);
}

void InitSwitchRamp(void* state, const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    (void)ConstructAt<SwitchRampState>(state);
}

void ExecuteSwitchAndRamp(void* state, const SoundNodeContext& context) noexcept {
    SwitchRampState& ramp = *static_cast<SwitchRampState*>(state);
    const float* in = context.AudioIn(1);
    float* out = context.AudioOut(0);
    const auto render = [&](uint32 from, uint32 to) noexcept {
        for (uint32 frame = from; frame < to; ++frame) {
            float value = in[frame];
            if (ramp.rampDone < ramp.rampTotal) {
                const float remaining =
                    1.0f - static_cast<float>(ramp.rampDone) / static_cast<float>(ramp.rampTotal);
                value += remaining * ramp.discontinuity;
                ++ramp.rampDone;
            }

            out[frame] = value;
            ramp.lastOutput = value;
        }
    };

    context.TriggerIn(0).ExecuteBlock(context.frames, render, [&](uint32 from, uint32 to) noexcept {
        // 바뀐 지점의 불연속 = 직전 출력 − 새 입력, 길이 = max(1, rate × 시간)(UE).
        ramp.discontinuity = ramp.lastOutput - in[from];
        const double frames = static_cast<double>(context.environment->mixRate) * context.TimeIn(2);
        ramp.rampTotal = frames > 1.0 ? static_cast<uint32>(frames) : 1u;
        ramp.rampDone = 0;
        render(from, to);
    });
}

// --- Stereo Panner ---

enum class PanningLaw : int32 {
    EqualPower = 0,
    Linear = 1
};

struct PannerState {
    float left = 0.0f;
    float right = 0.0f;
    float pan = 0.0f;
    int32 law = 0;
    bool initialized = false;
};

Result<void> DescribeStereoPanner(const SoundNodeSettings&, SoundNodeLayout& layout) noexcept {
    layout.AddInput("In", SoundPinType::Audio);
    layout.AddInput("Pan Amount", SoundPinType::Float, SoundValue::Float(0.0f));
    layout.AddInput("Panning Law", SoundPinType::Int,
                    SoundValue::Int(static_cast<int32>(PanningLaw::EqualPower)));
    layout.AddOutput("Out Left", SoundPinType::Audio);
    layout.AddOutput("Out Right", SoundPinType::Audio);
    return Result<void>::Success();
}

usize PannerStateBytes(const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    return sizeof(PannerState);
}

void InitPanner(void* state, const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    (void)ConstructAt<PannerState>(state);
}

// 이득이다(비율 = (pan + 1) ÷ 2): Equal Power는 왼쪽 cos(π/2 × 비율)·오른쪽 sin(π/2 × 비율),
// Linear는 왼쪽 1 − 비율·오른쪽 비율(UE는 좌우가 뒤집혀 있다 — 핀 설명대로 −1 = 왼쪽, 3.57.26절).
void PanGains(float pan, int32 law, float& left, float& right) noexcept {
    const double fraction = 0.5 * (static_cast<double>(pan) + 1.0);
    if (static_cast<PanningLaw>(law) == PanningLaw::Linear) {
        left = static_cast<float>(1.0 - fraction);
        right = static_cast<float>(fraction);
        return;
    }

    left = static_cast<float>(platform::PlatformMath::Cos(HalfPi * fraction));
    right = static_cast<float>(platform::PlatformMath::Sin(HalfPi * fraction));
}

void ExecuteStereoPanner(void* state, const SoundNodeContext& context) noexcept {
    PannerState& panner = *static_cast<PannerState*>(state);
    float pan = context.FloatIn(1);
    pan = pan < -1.0f ? -1.0f : (pan > 1.0f ? 1.0f : pan);
    const int32 law = context.IntIn(2);
    if (!panner.initialized) {
        PanGains(pan, law, panner.left, panner.right);
        panner.pan = pan;
        panner.law = law;
        panner.initialized = true;
    }

    const float* in = context.AudioIn(0);
    float* left = context.AudioOut(0);
    float* right = context.AudioOut(1);
    // 법칙만 바뀌어도 새 이득이다(UE는 pan이 바뀔 때만 다시 계산한다 — 3.57.26절).
    if (pan == panner.pan && law == panner.law) {
        for (uint32 frame = 0; frame < context.frames; ++frame) {
            left[frame] = in[frame] * panner.left;
            right[frame] = in[frame] * panner.right;
        }

        return;
    }

    float targetLeft = 0.0f;
    float targetRight = 0.0f;
    PanGains(pan, law, targetLeft, targetRight);
    const float step = 1.0f / static_cast<float>(context.frames);
    for (uint32 frame = 0; frame < context.frames; ++frame) {
        const float t = static_cast<float>(frame) * step;
        left[frame] = in[frame] * (panner.left + (targetLeft - panner.left) * t);
        right[frame] = in[frame] * (panner.right + (targetRight - panner.right) * t);
    }

    panner.left = targetLeft;
    panner.right = targetRight;
    panner.pan = pan;
    panner.law = law;
}

usize NoMathState(const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    return 0;
}

void NoMathInit(void*, const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
}

} // namespace

const SoundNodeType MathNode{
    "Sound.Math", 1, &DescribeMath, &NoMathState, &NoMathInit, &ExecuteMath, &CopySoundNodeState};
const SoundNodeType AbsNode{"Sound.Abs", 1,           &DescribeAbs,       &NoMathState,
                            &NoMathInit, &ExecuteAbs, &CopySoundNodeState};
const SoundNodeType MinNode{"Sound.Min",        1,           &DescribeMinMax,
                            &NoMathState,       &NoMathInit, &ExecuteMinMax<true>,
                            &CopySoundNodeState};
const SoundNodeType MaxNode{"Sound.Max",        1,           &DescribeMinMax,
                            &NoMathState,       &NoMathInit, &ExecuteMinMax<false>,
                            &CopySoundNodeState};
const SoundNodeType ClampNode{"Sound.Clamp",      1,           &DescribeClamp,
                              &NoMathState,       &NoMathInit, &ExecuteClamp,
                              &CopySoundNodeState};
const SoundNodeType MapRangeNode{"Sound.MapRange",   1,           &DescribeMapRange,
                                 &NoMathState,       &NoMathInit, &ExecuteMapRange,
                                 &CopySoundNodeState};
const SoundNodeType CrossfadeNode{"Sound.Crossfade",  1,
                                  &DescribeCrossfade, &CrossfadeStateBytes,
                                  &InitCrossfade,     &ExecuteCrossfade,
                                  &CopySoundNodeState};
const SoundNodeType SwitchAndRampNode{"Sound.SwitchAndRamp",  1,
                                      &DescribeSwitchAndRamp, &SwitchRampStateBytes,
                                      &InitSwitchRamp,        &ExecuteSwitchAndRamp,
                                      &CopySoundNodeState};
const SoundNodeType StereoPannerNode{"Sound.StereoPanner", 1,           &DescribeStereoPanner,
                                     &PannerStateBytes,    &InitPanner, &ExecuteStereoPanner,
                                     &CopySoundNodeState};

} // namespace rocks::soundgraph::nodes
