#include "DelayLine.h"
#include "OscillatorShapes.h"
#include "SoundNodeList.h"

#include <Core/Move.h>
#include <Platform/PlatformMath.h>

// ITD Panner·Mid-Side Encode·Decode 노드다(Docs/Design/AudioSystem 3.57.43절 f6f — UE
// MetasoundITDPannerNode·MetasoundMidSideNodes).
namespace rocks::soundgraph::nodes {

namespace {

// --- ITD Panner ---

constexpr float DefaultItdAngle = 90.0f;
constexpr float MaxItdAngle = 360.0f;
constexpr float DefaultItdHeadWidth = 34.0f;
// cm 폭 → m 반지름(UE 0.005)과 음속(m/s)이다.
constexpr double ItdHeadRadiusPerCm = 0.005;
constexpr double ItdSpeedOfSound = 343.0;
// 지연선 길이(s — UE FDelay Init 0.5)와 지연 ease 시간 상수(s — UE GetFactorForTau(0.1))다.
constexpr double ItdLineSeconds = 0.5;
constexpr double ItdEaseTau = 0.1;
constexpr double ItdHalf = 0.5;

struct ItdState {
    DelayLine left;
    DelayLine right;
    double leftDelay = 0.0;
    double rightDelay = 0.0;
    float leftGain = 0.0f;
    float rightGain = 0.0f;
    bool started = false;
    // 왼쪽 표본 capacity개, 오른쪽 capacity개가 뒤따른다.
};

uint32 ItdCapacity(uint32 rate) noexcept {
    return DelayLineCapacity(ItdLineSeconds, rate);
}

float* ItdLeftSamples(ItdState& state) noexcept {
    return reinterpret_cast<float*>(&state + 1);
}

float* ItdRightSamples(ItdState& state) noexcept {
    return ItdLeftSamples(state) + state.left.capacity;
}

Result<void> DescribeItdPanner(const SoundNodeSettings&, SoundNodeLayout& layout) noexcept {
    layout.AddInput("In", SoundPinType::Audio);
    layout.AddInput("Angle", SoundPinType::Float, SoundValue::Float(DefaultItdAngle));
    layout.AddInput("Distance Factor", SoundPinType::Float, SoundValue::Float(0.0f));
    layout.AddInput("Head Width", SoundPinType::Float, SoundValue::Float(DefaultItdHeadWidth));
    layout.AddOutput("Out Left", SoundPinType::Audio);
    layout.AddOutput("Out Right", SoundPinType::Audio);
    return Result<void>::Success();
}

usize ItdStateBytes(const SoundNodeSettings&, const SoundNodeEnvironment& environment) noexcept {
    return sizeof(ItdState) +
           2 * static_cast<usize>(ItdCapacity(environment.mixRate)) * sizeof(float);
}

void InitItdPanner(void* state, const SoundNodeSettings&,
                   const SoundNodeEnvironment& environment) noexcept {
    ItdState& itd = *ConstructAt<ItdState>(state);
    const uint32 capacity = ItdCapacity(environment.mixRate);
    InitDelayLine(itd.left, ItdLeftSamples(itd), capacity);
    InitDelayLine(itd.right, ItdRightSamples(itd), capacity);
}

void ExecuteItdPanner(void* state, const SoundNodeContext& context) noexcept {
    ItdState& itd = *static_cast<ItdState*>(state);
    const auto rate = static_cast<double>(context.environment->mixRate);
    float angle = context.FloatIn(1);
    angle = angle < 0.0f ? 0.0f : (angle > MaxItdAngle ? MaxItdAngle : angle);
    float distance = context.FloatIn(2);
    distance = distance < 0.0f ? 0.0f : (distance > 1.0f ? 1.0f : distance);
    const float widthPin = context.FloatIn(3);
    const double width = widthPin > 0.0f ? widthPin : 0.0;
    // UE UpdateParams: 단위원 위 음원(X 오른쪽), 귀는 x = ∓R.
    const double radians = static_cast<double>(angle) / MaxItdAngle * OscTwoPi;
    const double x = platform::PlatformMath::Cos(radians);
    const double y = platform::PlatformMath::Sin(radians);
    const double radius = ItdHeadRadiusPerCm * width;
    const double fraction = (x + 1.0) * ItdHalf;
    const double panLeft = platform::PlatformMath::Cos(ItdHalf * OscPi * fraction);
    const double panRight = platform::PlatformMath::Sin(ItdHalf * OscPi * fraction);
    const auto leftGain = static_cast<float>(panLeft + (ItdHalf - panLeft) * distance);
    const auto rightGain = static_cast<float>(panRight + (ItdHalf - panRight) * distance);
    const double toLeft = platform::PlatformMath::Sqrt(y * y + (radius + x) * (radius + x));
    const double toRight = platform::PlatformMath::Sqrt(y * y + (radius - x) * (radius - x));
    const double difference = (toLeft - toRight) / ItdSpeedOfSound * rate;
    const double leftTarget = difference > 0.0 ? difference : 0.0;
    const double rightTarget = difference > 0.0 ? 0.0 : -difference;
    if (!itd.started) {
        itd.started = true;
        itd.leftDelay = leftTarget;
        itd.rightDelay = rightTarget;
        itd.leftGain = leftGain;
        itd.rightGain = rightGain;
    }

    // 지연은 표본마다 ease(τ 0.1 s — UE는 계수를 두고도 쓰지 않아 바로 뛴다: 고침), 이득은 블록 안
    // 선형(앞 → 지금 — UE 엇갈린 판정 고침).
    const double ease = 1.0 - platform::PlatformMath::Exp(-1.0 / (ItdEaseTau * rate));
    const float leftStep = (leftGain - itd.leftGain) / static_cast<float>(context.frames);
    const float rightStep = (rightGain - itd.rightGain) / static_cast<float>(context.frames);
    float* leftSamples = ItdLeftSamples(itd);
    float* rightSamples = ItdRightSamples(itd);
    const float* in = context.AudioIn(0);
    float* outLeft = context.AudioOut(0);
    float* outRight = context.AudioOut(1);
    for (uint32 frame = 0; frame < context.frames; ++frame) {
        itd.leftDelay += ease * (leftTarget - itd.leftDelay);
        itd.rightDelay += ease * (rightTarget - itd.rightDelay);
        SetDelayLineFrames(itd.left, itd.leftDelay);
        SetDelayLineFrames(itd.right, itd.rightDelay);
        const auto position = static_cast<float>(frame);
        outLeft[frame] = ProcessDelayLine(itd.left, leftSamples, in[frame]) *
                         (itd.leftGain + leftStep * position);
        outRight[frame] = ProcessDelayLine(itd.right, rightSamples, in[frame]) *
                          (itd.rightGain + rightStep * position);
    }

    itd.leftGain = leftGain;
    itd.rightGain = rightGain;
}

// --- Mid-Side ---

constexpr float DefaultMidSideSpread = 0.5f;
constexpr double MidSideSquareRootTwo = 1.4142135623730951;

struct MidSideState {
    float mid = 0.0f;
    float side = 0.0f;
    bool started = false;
};

// 배율(UE UpdateScale): m = √2·cos(spread·π/2), s = √2·sin(spread·π/2), Equal Power가 아니면 [0,
// 1].
void MidSideScales(const SoundNodeContext& context, float& mid, float& side) noexcept {
    float spread = context.FloatIn(2);
    spread = spread < 0.0f ? 0.0f : (spread > 1.0f ? 1.0f : spread);
    const double angle = static_cast<double>(spread) * ItdHalf * OscPi;
    double m = MidSideSquareRootTwo * platform::PlatformMath::Cos(angle);
    double s = MidSideSquareRootTwo * platform::PlatformMath::Sin(angle);
    if (!context.BoolIn(3)) {
        m = m < 0.0 ? 0.0 : (m > 1.0 ? 1.0 : m);
        s = s < 0.0 ? 0.0 : (s > 1.0 ? 1.0 : s);
    }

    mid = static_cast<float>(m);
    side = static_cast<float>(s);
}

Result<void> DescribeMidSideEncode(const SoundNodeSettings&, SoundNodeLayout& layout) noexcept {
    layout.AddInput("In Left", SoundPinType::Audio);
    layout.AddInput("In Right", SoundPinType::Audio);
    layout.AddInput("Spread Amount", SoundPinType::Float, SoundValue::Float(DefaultMidSideSpread));
    layout.AddInput("Equal Power", SoundPinType::Bool, SoundValue::Bool(false));
    layout.AddOutput("Out Mid", SoundPinType::Audio);
    layout.AddOutput("Out Side", SoundPinType::Audio);
    return Result<void>::Success();
}

Result<void> DescribeMidSideDecode(const SoundNodeSettings&, SoundNodeLayout& layout) noexcept {
    layout.AddInput("In Mid", SoundPinType::Audio);
    layout.AddInput("In Side", SoundPinType::Audio);
    layout.AddInput("Spread Amount", SoundPinType::Float, SoundValue::Float(DefaultMidSideSpread));
    layout.AddInput("Equal Power", SoundPinType::Bool, SoundValue::Bool(false));
    layout.AddOutput("Out Left", SoundPinType::Audio);
    layout.AddOutput("Out Right", SoundPinType::Audio);
    return Result<void>::Success();
}

usize MidSideStateBytes(const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    return sizeof(MidSideState);
}

void InitMidSide(void* state, const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    (void)ConstructAt<MidSideState>(state);
}

// mid·side 배율을 따로 블록 안 선형으로 옮기며 body(frame, mid 배율, side 배율)를 부른다(UE는 Mid만
// 보고 Side 페이드를 건너뛴다 — 고침).
template <class Body>
void RunMidSide(MidSideState& midSide, const SoundNodeContext& context, Body&& body) noexcept {
    float mid = 0.0f;
    float side = 0.0f;
    MidSideScales(context, mid, side);
    if (!midSide.started) {
        midSide.started = true;
        midSide.mid = mid;
        midSide.side = side;
    }

    const float midStep = (mid - midSide.mid) / static_cast<float>(context.frames);
    const float sideStep = (side - midSide.side) / static_cast<float>(context.frames);
    for (uint32 frame = 0; frame < context.frames; ++frame) {
        const auto position = static_cast<float>(frame);
        body(frame, midSide.mid + midStep * position, midSide.side + sideStep * position);
    }

    midSide.mid = mid;
    midSide.side = side;
}

void ExecuteMidSideEncode(void* state, const SoundNodeContext& context) noexcept {
    const float* left = context.AudioIn(0);
    const float* right = context.AudioIn(1);
    float* outMid = context.AudioOut(0);
    float* outSide = context.AudioOut(1);
    RunMidSide(*static_cast<MidSideState*>(state), context,
               [&](uint32 frame, float mid, float side) noexcept {
                   // UE EncodeMidSide: Mid = L + R, Side = L − R(0.5 없음).
                   outMid[frame] = (left[frame] + right[frame]) * mid;
                   outSide[frame] = (left[frame] - right[frame]) * side;
               });
}

void ExecuteMidSideDecode(void* state, const SoundNodeContext& context) noexcept {
    const float* inMid = context.AudioIn(0);
    const float* inSide = context.AudioIn(1);
    float* left = context.AudioOut(0);
    float* right = context.AudioOut(1);
    RunMidSide(*static_cast<MidSideState*>(state), context,
               [&](uint32 frame, float mid, float side) noexcept {
                   // UE DecodeMidSide: L = (M + S)/2, R = (M − S)/2(배율은 입력에).
                   const float scaledMid = inMid[frame] * mid;
                   const float scaledSide = inSide[frame] * side;
                   left[frame] = 0.5f * scaledMid + 0.5f * scaledSide;
                   right[frame] = (scaledMid - scaledSide) * 0.5f;
               });
}

} // namespace

const SoundNodeType ItdPannerNode{
    "Sound.ItdPanner",  1, &DescribeItdPanner, &ItdStateBytes, &InitItdPanner, &ExecuteItdPanner,
    &CopySoundNodeState};

const SoundNodeType MidSideEncodeNode{"Sound.MidSideEncode",  1,
                                      &DescribeMidSideEncode, &MidSideStateBytes,
                                      &InitMidSide,           &ExecuteMidSideEncode,
                                      &CopySoundNodeState};

const SoundNodeType MidSideDecodeNode{"Sound.MidSideDecode",  1,
                                      &DescribeMidSideDecode, &MidSideStateBytes,
                                      &InitMidSide,           &ExecuteMidSideDecode,
                                      &CopySoundNodeState};

} // namespace rocks::soundgraph::nodes
