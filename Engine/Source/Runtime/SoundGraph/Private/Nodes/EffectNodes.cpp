#include "DelayLine.h"
#include "OscillatorShapes.h"
#include "SoundNodeList.h"

#include <Audio/SampleShaping.h>
#include <Core/Move.h>
#include <Platform/PlatformMath.h>

// 지연·변조 효과 노드다(Docs/Design/AudioSystem 3.57.40절 f6c1 — UE Stereo Delay·Flanger·
// Bitcrusher·Ring Modulator·WaveShaper).
namespace rocks::soundgraph::nodes {

namespace {

usize EffectNoState(const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    return 0;
}

void EffectNoInit(void*, const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
}

float ClampEffect(float value, float low, float high) noexcept {
    return value < low ? low : (value > high ? high : value);
}

constexpr double EffectMillisecondsPerSecond = 1000.0;

// --- Stereo Delay ---

enum class StereoDelayMode : int32 {
    Normal = 0,
    Cross = 1,
    PingPong = 2
};

constexpr int32 LastStereoDelayMode = static_cast<int32>(StereoDelayMode::PingPong);
constexpr float DefaultStereoMaxDelaySeconds = 2.5f;
constexpr double DefaultStereoDelaySeconds = 1.0;
constexpr float DefaultStereoDelayRatio = 0.1f;
// UE SMALL_NUMBER — 되먹임 상한 1 − ε(float로 1)과 되먹임 없음 판정이다(f5 Delay와 같다).
constexpr float StereoSmallNumber = 1.0e-8f;

// 두 지연선이다. 왼쪽 표본 capacity개, 오른쪽 capacity개가 뒤따른다.
struct StereoDelayState {
    DelayLine left;
    DelayLine right;
};

float StereoMaxSeconds(const SoundNodeSettings& settings) noexcept {
    return DelayLineMaxSeconds(settings.floats[0], DefaultStereoMaxDelaySeconds);
}

uint32 StereoCapacity(const SoundNodeSettings& settings, uint32 rate) noexcept {
    return DelayLineCapacity(static_cast<double>(StereoMaxSeconds(settings)), rate);
}

float* StereoLeftSamples(StereoDelayState& state) noexcept {
    return reinterpret_cast<float*>(&state + 1);
}

float* StereoRightSamples(StereoDelayState& state) noexcept {
    return StereoLeftSamples(state) + state.left.capacity;
}

Result<void> DescribeStereoDelay(const SoundNodeSettings&, SoundNodeLayout& layout) noexcept {
    layout.AddInput("In Left", SoundPinType::Audio);
    layout.AddInput("In Right", SoundPinType::Audio);
    layout.AddInput("Delay Mode", SoundPinType::Int,
                    SoundValue::Int(static_cast<int32>(StereoDelayMode::PingPong)));
    layout.AddInput("Delay Time", SoundPinType::Time, SoundValue::Time(DefaultStereoDelaySeconds));
    layout.AddInput("Delay Ratio", SoundPinType::Float, SoundValue::Float(DefaultStereoDelayRatio));
    layout.AddInput("Dry Level", SoundPinType::Float, SoundValue::Float(0.0f));
    layout.AddInput("Wet Level", SoundPinType::Float, SoundValue::Float(1.0f));
    layout.AddInput("Feedback", SoundPinType::Float, SoundValue::Float(0.0f));
    layout.AddInput("Reset", SoundPinType::Trigger);
    layout.AddOutput("Out Left", SoundPinType::Audio);
    layout.AddOutput("Out Right", SoundPinType::Audio);
    return Result<void>::Success();
}

usize StereoDelayStateBytes(const SoundNodeSettings& settings,
                            const SoundNodeEnvironment& environment) noexcept {
    return sizeof(StereoDelayState) +
           2 * static_cast<usize>(StereoCapacity(settings, environment.mixRate)) * sizeof(float);
}

void InitStereoDelay(void* state, const SoundNodeSettings& settings,
                     const SoundNodeEnvironment& environment) noexcept {
    StereoDelayState& stereo = *ConstructAt<StereoDelayState>(state);
    const uint32 capacity = StereoCapacity(settings, environment.mixRate);
    InitDelayLine(stereo.left, StereoLeftSamples(stereo), capacity);
    InitDelayLine(stereo.right, StereoRightSamples(stereo), capacity);
}

void ExecuteStereoDelay(void* state, const SoundNodeContext& context) noexcept {
    StereoDelayState& stereo = *static_cast<StereoDelayState*>(state);
    float* leftSamples = StereoLeftSamples(stereo);
    float* rightSamples = StereoRightSamples(stereo);
    // Reset trigger는 블록 처음에 두 줄을 비운다(UE Reset — fade 없음).
    if (context.TriggerIn(8).count != 0) {
        ClearDelayLine(stereo.left, leftSamples);
        ClearDelayLine(stereo.right, rightSamples);
    }

    const uint32 rate = context.environment->mixRate;
    const double maximum = static_cast<double>(StereoMaxSeconds(*context.settings));
    double seconds = context.TimeIn(3);
    seconds = seconds < 0.0 ? 0.0 : (seconds > maximum ? maximum : seconds);
    const float ratio = ClampEffect(context.FloatIn(4), -1.0f, 1.0f);
    // 바로 바꾼다(최대 넘는 요청은 지연선이 자른다 — UE 묵은 ease 고침).
    SetDelayLineSeconds(stereo.left, seconds * (1.0 + ratio), rate);
    SetDelayLineSeconds(stereo.right, seconds * (1.0 - ratio), rate);
    int32 mode = context.IntIn(2);
    mode = mode < 0 ? 0 : (mode > LastStereoDelayMode ? LastStereoDelayMode : mode);
    const float dry = ClampEffect(context.FloatIn(5), 0.0f, 1.0f);
    const float wet = ClampEffect(context.FloatIn(6), 0.0f, 1.0f);
    const float feedback = ClampEffect(context.FloatIn(7), 0.0f, 1.0f - StereoSmallNumber);
    const float* inLeft = context.AudioIn(0);
    const float* inRight = context.AudioIn(1);
    float* outLeft = context.AudioOut(0);
    float* outRight = context.AudioOut(1);
    const bool crossInput = mode != static_cast<int32>(StereoDelayMode::Normal);
    const bool crossFeedback = mode == static_cast<int32>(StereoDelayMode::PingPong);
    const bool silentFeedback = feedback <= StereoSmallNumber;
    for (uint32 frame = 0; frame < context.frames; ++frame) {
        float leftIn = crossInput ? inRight[frame] : inLeft[frame];
        float rightIn = crossInput ? inLeft[frame] : inRight[frame];
        if (!silentFeedback) {
            // 되먹임 원천은 쓰기 전 읽기다(UE Read()). Ping Pong은 맞은편 줄에서 받는다.
            const float leftEcho = ReadDelayLine(stereo.left, leftSamples, stereo.left.delay);
            const float rightEcho = ReadDelayLine(stereo.right, rightSamples, stereo.right.delay);
            leftIn += feedback * (crossFeedback ? rightEcho : leftEcho);
            rightIn += feedback * (crossFeedback ? leftEcho : rightEcho);
        }

        outLeft[frame] =
            wet * ProcessDelayLine(stereo.left, leftSamples, leftIn) + dry * inLeft[frame];
        outRight[frame] =
            wet * ProcessDelayLine(stereo.right, rightSamples, rightIn) + dry * inRight[frame];
    }
}

// --- Flanger ---

constexpr float DefaultFlangerRate = 0.5f;
constexpr float DefaultFlangerDepth = 0.5f;
constexpr float DefaultFlangerCenter = 0.5f;
constexpr float DefaultFlangerMix = 0.5f;
// 변조 주파수·중심 지연(ms) 상한이다(UE). 지연 최대는 중심 + 깊이 = 40 ms다.
constexpr float MaxFlangerRate = 20.0f;
constexpr float MaxFlangerCenterMs = 20.0f;
constexpr double FlangerLineSeconds = 2.0 * MaxFlangerCenterMs / EffectMillisecondsPerSecond;
// 지연선 여유 칸(최대 지연이 정확히 끝 칸에 오지 않게)이다.
constexpr uint32 FlangerLineSpareFrames = 2;

struct FlangerState {
    DelayLine line;
    double phase = 0.0;
    double previousDelay = 0.0;
    bool started = false;
    // 지연선 표본이 뒤따른다.
};

uint32 FlangerCapacity(uint32 rate) noexcept {
    return DelayLineCapacity(FlangerLineSeconds, rate) + FlangerLineSpareFrames;
}

float* FlangerSamples(FlangerState& state) noexcept {
    return reinterpret_cast<float*>(&state + 1);
}

Result<void> DescribeFlanger(const SoundNodeSettings&, SoundNodeLayout& layout) noexcept {
    layout.AddInput("In Audio", SoundPinType::Audio);
    layout.AddInput("Modulation Rate", SoundPinType::Float, SoundValue::Float(DefaultFlangerRate));
    layout.AddInput("Modulation Depth", SoundPinType::Float,
                    SoundValue::Float(DefaultFlangerDepth));
    layout.AddInput("Center Delay", SoundPinType::Float, SoundValue::Float(DefaultFlangerCenter));
    layout.AddInput("Mix Level", SoundPinType::Float, SoundValue::Float(DefaultFlangerMix));
    layout.AddOutput("Out Audio", SoundPinType::Audio);
    return Result<void>::Success();
}

usize FlangerStateBytes(const SoundNodeSettings&,
                        const SoundNodeEnvironment& environment) noexcept {
    return sizeof(FlangerState) +
           static_cast<usize>(FlangerCapacity(environment.mixRate)) * sizeof(float);
}

void InitFlanger(void* state, const SoundNodeSettings&,
                 const SoundNodeEnvironment& environment) noexcept {
    FlangerState& flanger = *ConstructAt<FlangerState>(state);
    InitDelayLine(flanger.line, FlangerSamples(flanger), FlangerCapacity(environment.mixRate));
}

void ExecuteFlanger(void* state, const SoundNodeContext& context) noexcept {
    FlangerState& flanger = *static_cast<FlangerState*>(state);
    float* samples = FlangerSamples(flanger);
    const auto rate = static_cast<double>(context.environment->mixRate);
    // 설정 순서는 UE와 같다(깊이는 새 중심 지연으로 자른다).
    const float modulation = ClampEffect(context.FloatIn(1), 0.0f, MaxFlangerRate);
    const float center = ClampEffect(context.FloatIn(3), 0.0f, MaxFlangerCenterMs);
    const float depth = ClampEffect(context.FloatIn(2), 0.0f, center);
    const float mix = ClampEffect(context.FloatIn(4), 0.0f, 1.0f);
    // LFO는 블록마다 한 값이다(UE — 위상 0부터, 블록 길이만큼 전진).
    const double lfo = platform::PlatformMath::Sin(flanger.phase);
    flanger.phase +=
        OscTwoPi * static_cast<double>(modulation) * static_cast<double>(context.frames) / rate;
    while (flanger.phase >= OscTwoPi) {
        flanger.phase -= OscTwoPi;
    }

    const double target = (static_cast<double>(depth) * lfo + static_cast<double>(center)) * rate /
                          EffectMillisecondsPerSecond;
    if (!flanger.started) {
        flanger.started = true;
        flanger.previousDelay = target;
    }

    // 앞 블록 지연에서 이번 지연까지 표본마다 선형으로 옮긴다(UE 블록 계단 고침).
    const double step = (target - flanger.previousDelay) / static_cast<double>(context.frames);
    const float* in = context.AudioIn(0);
    float* out = context.AudioOut(0);
    for (uint32 frame = 0; frame < context.frames; ++frame) {
        SetDelayLineFrames(flanger.line,
                           flanger.previousDelay + step * static_cast<double>(frame + 1));
        const float delayed = ProcessDelayLine(flanger.line, samples, in[frame]);
        out[frame] = delayed * mix + in[frame] * (1.0f - mix);
    }

    flanger.previousDelay = target;
}

// --- Bitcrusher ---

constexpr float DefaultCrushRate = 8000.0f;
constexpr float DefaultCrushBits = 8.0f;
constexpr float MaxCrushBits = 32.0f;

Result<void> DescribeBitcrusher(const SoundNodeSettings&, SoundNodeLayout& layout) noexcept {
    layout.AddInput("Audio", SoundPinType::Audio);
    layout.AddInput("Sample Rate", SoundPinType::Float, SoundValue::Float(DefaultCrushRate));
    layout.AddInput("Bit Depth", SoundPinType::Float, SoundValue::Float(DefaultCrushBits));
    // 문서 핀 키는 노드 안에서 유일하다(UE는 입출력 모두 "Audio").
    layout.AddOutput("Out", SoundPinType::Audio);
    return Result<void>::Success();
}

usize BitcrusherStateBytes(const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    return sizeof(audio::BitCrushState);
}

void InitBitcrusher(void* state, const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    (void)ConstructAt<audio::BitCrushState>(state);
}

void ExecuteBitcrusher(void* state, const SoundNodeContext& context) noexcept {
    audio::BitCrushState& crusher = *static_cast<audio::BitCrushState*>(state);
    const auto rate = static_cast<float>(context.environment->mixRate);
    const audio::BitCrushSettings settings = audio::MakeBitCrush(
        context.FloatIn(1), ClampEffect(context.FloatIn(2), 1.0f, MaxCrushBits), rate);
    const float* in = context.AudioIn(0);
    float* out = context.AudioOut(0);
    for (uint32 frame = 0; frame < context.frames; ++frame) {
        out[frame] = audio::StepBitCrush(settings, crusher, in[frame]);
    }
}

// --- Ring Modulator ---

Result<void> DescribeRingMod(const SoundNodeSettings&, SoundNodeLayout& layout) noexcept {
    layout.AddInput("In Carrier", SoundPinType::Audio);
    layout.AddInput("In Modulator", SoundPinType::Audio);
    layout.AddOutput("Out Audio", SoundPinType::Audio);
    return Result<void>::Success();
}

void ExecuteRingMod(void*, const SoundNodeContext& context) noexcept {
    const float* carrier = context.AudioIn(0);
    const float* modulator = context.AudioIn(1);
    float* out = context.AudioOut(0);
    for (uint32 frame = 0; frame < context.frames; ++frame) {
        out[frame] = carrier[frame] * modulator[frame];
    }
}

// --- WaveShaper ---

using audio::WaveShaperType;

constexpr int32 LastWaveShaperType = static_cast<int32>(WaveShaperType::HardClip);

Result<void> DescribeWaveShaper(const SoundNodeSettings&, SoundNodeLayout& layout) noexcept {
    layout.AddInput("In", SoundPinType::Audio);
    layout.AddInput("Amount", SoundPinType::Float, SoundValue::Float(1.0f));
    layout.AddInput("Bias", SoundPinType::Float, SoundValue::Float(0.0f));
    layout.AddInput("OutputGain", SoundPinType::Float, SoundValue::Float(1.0f));
    layout.AddInput("Type", SoundPinType::Int,
                    SoundValue::Int(static_cast<int32>(WaveShaperType::Sine)));
    layout.AddOutput("Out", SoundPinType::Audio);
    return Result<void>::Success();
}

void ExecuteWaveShaper(void*, const SoundNodeContext& context) noexcept {
    const audio::WaveShaperSettings settings = audio::MakeWaveShaper(context.FloatIn(1));
    const double bias = ClampEffect(context.FloatIn(2), -1.0f, 1.0f);
    const double gain = context.FloatIn(3);
    int32 type = context.IntIn(4);
    type = type < 0 ? 0 : (type > LastWaveShaperType ? LastWaveShaperType : type);
    const float* in = context.AudioIn(0);
    float* out = context.AudioOut(0);
    for (uint32 frame = 0; frame < context.frames; ++frame) {
        const double shaped = (static_cast<double>(in[frame]) + bias) * settings.amount;
        out[frame] = static_cast<float>(
            gain * audio::ShapeSample(static_cast<WaveShaperType>(type), settings, shaped));
    }
}

} // namespace

const SoundNodeType StereoDelayNode{"Sound.StereoDelay",  1,
                                    &DescribeStereoDelay, &StereoDelayStateBytes,
                                    &InitStereoDelay,     &ExecuteStereoDelay,
                                    &CopySoundNodeState};

const SoundNodeType FlangerNode{
    "Sound.Flanger",    1, &DescribeFlanger, &FlangerStateBytes, &InitFlanger, &ExecuteFlanger,
    &CopySoundNodeState};

const SoundNodeType BitcrusherNode{"Sound.Bitcrusher",  1,
                                   &DescribeBitcrusher, &BitcrusherStateBytes,
                                   &InitBitcrusher,     &ExecuteBitcrusher,
                                   &CopySoundNodeState};

const SoundNodeType RingModNode{
    "Sound.RingMod",    1, &DescribeRingMod, &EffectNoState, &EffectNoInit, &ExecuteRingMod,
    &CopySoundNodeState};

const SoundNodeType WaveShaperNode{
    "Sound.WaveShaper", 1, &DescribeWaveShaper, &EffectNoState, &EffectNoInit, &ExecuteWaveShaper,
    &CopySoundNodeState};

} // namespace rocks::soundgraph::nodes
