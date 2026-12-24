#include "DelayLine.h"
#include "OscillatorShapes.h"
#include "SoundNodeList.h"

#include <Audio/Biquad.h>
#include <Audio/EnvelopeDetector.h>
#include <Core/Move.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>

// Diffuser·Delay Pitch Shift·Subharmonizer 노드다(Docs/Design/AudioSystem 3.57.42절 f6e1 — UE
// MetasoundDiffuserNode·MetasoundDopplerPitchShiftNode·MetasoundSubharmonizerNode).
namespace rocks::soundgraph::nodes {

namespace {

// --- Diffuser ---

constexpr uint32 DiffuserFilterCount = 6;
// all-pass 지연(ms — UE 표)이다.
constexpr float DiffuserDelaysMs[DiffuserFilterCount] = {5.3125f, 1.1458f, 11.5833f,
                                                         9.1875f, 1.21f,   7.104167f};
constexpr int32 DefaultDiffuserDepth = 4;
constexpr float DefaultDiffuserFeedback = 0.707f;
// 되먹임 상한(UE 1 − KINDA_SMALL_NUMBER)이다.
constexpr float MaxDiffuserFeedback = 1.0f - 1.0e-4f;
constexpr float DiffuserMillisecondsPerSecond = 1000.0f;

struct DiffuserAllPass {
    uint32 size = 1;
    uint32 position = 0;
    uint32 offset = 0;
};

struct DiffuserState {
    DiffuserAllPass filters[DiffuserFilterCount];
    uint32 depth = 0;
    // all-pass 지연선 표본이 뒤따른다(필터 순서대로).
};

// UE (int32)(float(fs/1000) · ms) — float 곱 뒤 자름(48 kHz {255, 54, 555, 441, 58, 341})이다.
uint32 DiffuserDelayFrames(uint32 rate, uint32 index) noexcept {
    const float framesPerMs = static_cast<float>(rate) / DiffuserMillisecondsPerSecond;
    const auto frames = static_cast<uint32>(framesPerMs * DiffuserDelaysMs[index]);
    return frames > 0 ? frames : 1;
}

uint32 DiffuserTotalFrames(uint32 rate) noexcept {
    uint32 total = 0;
    for (uint32 index = 0; index < DiffuserFilterCount; ++index) {
        total += DiffuserDelayFrames(rate, index);
    }

    return total;
}

float* DiffuserSamples(DiffuserState& state) noexcept {
    return reinterpret_cast<float*>(&state + 1);
}

Result<void> DescribeDiffuser(const SoundNodeSettings&, SoundNodeLayout& layout) noexcept {
    layout.AddInput("Input Audio", SoundPinType::Audio);
    layout.AddInput("Depth", SoundPinType::Int, SoundValue::Int(DefaultDiffuserDepth));
    layout.AddInput("Feedback", SoundPinType::Float, SoundValue::Float(DefaultDiffuserFeedback));
    layout.AddOutput("Output Audio", SoundPinType::Audio);
    return Result<void>::Success();
}

usize DiffuserStateBytes(const SoundNodeSettings&,
                         const SoundNodeEnvironment& environment) noexcept {
    return sizeof(DiffuserState) +
           static_cast<usize>(DiffuserTotalFrames(environment.mixRate)) * sizeof(float);
}

void ClearDiffuserFilter(DiffuserState& state, uint32 index) noexcept {
    DiffuserAllPass& filter = state.filters[index];
    float* samples = DiffuserSamples(state) + filter.offset;
    for (uint32 frame = 0; frame < filter.size; ++frame) {
        samples[frame] = 0.0f;
    }

    filter.position = 0;
}

void InitDiffuser(void* state, const SoundNodeSettings&,
                  const SoundNodeEnvironment& environment) noexcept {
    DiffuserState& diffuser = *ConstructAt<DiffuserState>(state);
    uint32 offset = 0;
    for (uint32 index = 0; index < DiffuserFilterCount; ++index) {
        diffuser.filters[index].size = DiffuserDelayFrames(environment.mixRate, index);
        diffuser.filters[index].offset = offset;
        offset += diffuser.filters[index].size;
        ClearDiffuserFilter(diffuser, index);
    }
}

void ExecuteDiffuser(void* state, const SoundNodeContext& context) noexcept {
    DiffuserState& diffuser = *static_cast<DiffuserState*>(state);
    // Depth는 블록마다 읽는다(UE는 생성 때만). 늘어난 필터는 비운 상태로 시작한다.
    int32 depthPin = context.IntIn(1);
    depthPin = depthPin < 1 ? 1
                            : (depthPin > static_cast<int32>(DiffuserFilterCount)
                                   ? static_cast<int32>(DiffuserFilterCount)
                                   : depthPin);
    const auto depth = static_cast<uint32>(depthPin);
    for (uint32 index = diffuser.depth; index < depth; ++index) {
        ClearDiffuserFilter(diffuser, index);
    }

    diffuser.depth = depth;
    float feedback = context.FloatIn(2);
    feedback =
        feedback < 0.0f ? 0.0f : (feedback > MaxDiffuserFeedback ? MaxDiffuserFeedback : feedback);
    const float* in = context.AudioIn(0);
    float* out = context.AudioOut(0);
    float* samples = DiffuserSamples(diffuser);
    for (uint32 frame = 0; frame < context.frames; ++frame) {
        float value = in[frame];
        for (uint32 index = 0; index < depth; ++index) {
            DiffuserAllPass& filter = diffuser.filters[index];
            float* ring = samples + filter.offset;
            // UE FLongDelayAPF: w = x + g·w[n − D], y = −g·w + w[n − D].
            const float delayed = ring[filter.position];
            const float w = value + feedback * delayed;
            value = -feedback * w + delayed;
            ring[filter.position] = w;
            filter.position = filter.position + 1 == filter.size ? 0 : filter.position + 1;
        }

        out[frame] = value;
    }
}

// --- Delay Pitch Shift ---

constexpr double PitchShiftMaxSemitones = 72.0;
constexpr double PitchShiftSemitonesPerOctave = 12.0;
constexpr double DefaultPitchShiftDelayMs = 30.0;
constexpr double MinPitchShiftDelayMs = 10.0;
constexpr double MaxPitchShiftDelayMs = 100.0;
constexpr double PitchShiftMillisecondsPerSecond = 1000.0;
// 창 길이 ease(UE FExponentialEase — 표본마다 0.001, 차이 1e−4 미만이면 멈춤)다.
constexpr double PitchShiftEaseFactor = 0.001;
constexpr double PitchShiftEaseThreshold = 1.0e-4;
constexpr double PitchShiftHalfTurn = 0.5;

struct PitchShiftState {
    DelayLine line;
    double phase = 0.0;
    double currentMs = 0.0;
    double targetMs = 0.0;
    bool started = false;
    // 지연선 표본이 뒤따른다.
};

uint32 PitchShiftCapacity(uint32 rate) noexcept {
    return DelayLineCapacity(MaxPitchShiftDelayMs / PitchShiftMillisecondsPerSecond, rate);
}

float* PitchShiftSamples(PitchShiftState& state) noexcept {
    return reinterpret_cast<float*>(&state + 1);
}

Result<void> DescribePitchShift(const SoundNodeSettings&, SoundNodeLayout& layout) noexcept {
    layout.AddInput("In", SoundPinType::Audio);
    layout.AddInput("Pitch Shift", SoundPinType::Float, SoundValue::Float(0.0f));
    layout.AddInput("Delay Length", SoundPinType::Float,
                    SoundValue::Float(static_cast<float>(DefaultPitchShiftDelayMs)));
    layout.AddOutput("Out", SoundPinType::Audio);
    return Result<void>::Success();
}

usize PitchShiftStateBytes(const SoundNodeSettings&,
                           const SoundNodeEnvironment& environment) noexcept {
    return sizeof(PitchShiftState) +
           static_cast<usize>(PitchShiftCapacity(environment.mixRate)) * sizeof(float);
}

void InitPitchShift(void* state, const SoundNodeSettings&,
                    const SoundNodeEnvironment& environment) noexcept {
    PitchShiftState& shift = *ConstructAt<PitchShiftState>(state);
    InitDelayLine(shift.line, PitchShiftSamples(shift), PitchShiftCapacity(environment.mixRate));
}

double ClampPitchShift(double value, double low, double high) noexcept {
    return value < low ? low : (value > high ? high : value);
}

void ExecutePitchShift(void* state, const SoundNodeContext& context) noexcept {
    PitchShiftState& shift = *static_cast<PitchShiftState*>(state);
    float* samples = PitchShiftSamples(shift);
    const auto rate = static_cast<double>(context.environment->mixRate);
    const double semitones =
        ClampPitchShift(context.FloatIn(1), -PitchShiftMaxSemitones, PitchShiftMaxSemitones);
    // 0이면 정확히 1이다(UE GetFrequencyMultiplier).
    const double ratio =
        semitones == 0.0
            ? 1.0
            : platform::PlatformMath::Pow(2.0, semitones / PitchShiftSemitonesPerOctave);
    shift.targetMs =
        ClampPitchShift(context.FloatIn(2), MinPitchShiftDelayMs, MaxPitchShiftDelayMs);
    if (!shift.started) {
        shift.started = true;
        shift.currentMs = shift.targetMs;
    }

    const double framesPerMs = rate / PitchShiftMillisecondsPerSecond;
    const float* in = context.AudioIn(0);
    float* out = context.AudioOut(0);
    for (uint32 frame = 0; frame < context.frames; ++frame) {
        // 위상 증가는 이번 ease 걸음 전 창 길이로 정한다(UE 순서).
        const double window = shift.currentMs > 1.0 ? shift.currentMs : 1.0;
        const double increment = (1.0 - ratio) / (window / PitchShiftMillisecondsPerSecond) / rate;
        const double difference = shift.targetMs - shift.currentMs;
        if ((difference < 0.0 ? -difference : difference) >= PitchShiftEaseThreshold) {
            shift.currentMs += PitchShiftEaseFactor * difference;
        }

        const double first = shift.phase;
        double second = first + PitchShiftHalfTurn;
        second -= platform::PlatformMath::Floor(second);
        const double firstGain = platform::PlatformMath::Cos(OscPi * (first - PitchShiftHalfTurn));
        const double secondGain =
            platform::PlatformMath::Cos(OscPi * (second - PitchShiftHalfTurn));
        double phase = first + increment;
        if (phase > 1.0) {
            phase -= platform::PlatformMath::Floor(phase);
        } else if (phase < 0.0) {
            phase = 1.0 - (-phase - platform::PlatformMath::Floor(-phase));
        }

        shift.phase = phase;
        // 쓰고 읽는다(지연 0은 지금 입력 — UE는 읽고 써 1 frame 미만이 가장 오래된 칸: 고침).
        WriteDelayLine(shift.line, samples, in[frame]);
        const double firstTap =
            ReadDelayLine(shift.line, samples, shift.currentMs * first * framesPerMs);
        const double secondTap =
            ReadDelayLine(shift.line, samples, shift.currentMs * second * framesPerMs);
        AdvanceDelayLine(shift.line);
        out[frame] = static_cast<float>(firstGain * firstTap + secondGain * secondTap);
    }
}

// --- Subharmonizer ---

constexpr float DefaultSubharmonicFrequency = 80.0f;
constexpr float MinSubharmonicFrequency = 20.0f;
constexpr int32 MaxSubharmonic = 6;
// 필터 대역폭(옥타브 — UE FBiquadFilter Init 기본값)이다.
constexpr float SubharmonicFilterBandwidth = 2.0f;
// 입력 엔벌로프(UE — attack 10·release 100 ms, Peak, analog)다.
constexpr float SubharmonicAttackMs = 10.0f;
constexpr float SubharmonicReleaseMs = 100.0f;
constexpr float SubharmonicHighPassRatio = 0.5f;

struct SubharmonizerState {
    audio::EnvelopeState envelope;
    audio::Biquad inputLowPass;
    audio::Biquad outputLowPass;
    audio::Biquad outputHighPass;
    bool lastSign = false;
    bool polarity = false;
    uint32 count = 0;
    float previousGain = 0.0f;
    bool started = false;
};

Result<void> DescribeSubharmonizer(const SoundNodeSettings&, SoundNodeLayout& layout) noexcept {
    layout.AddInput("Audio In", SoundPinType::Audio);
    layout.AddInput("Filter Frequency", SoundPinType::Float,
                    SoundValue::Float(DefaultSubharmonicFrequency));
    layout.AddInput("Gain (Lin)", SoundPinType::Float, SoundValue::Float(1.0f));
    layout.AddInput("Subharmonic", SoundPinType::Int, SoundValue::Int(1));
    layout.AddInput("Octaver Mode", SoundPinType::Bool, SoundValue::Bool(false));
    layout.AddOutput("Audio Out", SoundPinType::Audio);
    return Result<void>::Success();
}

usize SubharmonizerStateBytes(const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    return sizeof(SubharmonizerState);
}

void InitSubharmonizer(void* state, const SoundNodeSettings&,
                       const SoundNodeEnvironment&) noexcept {
    (void)ConstructAt<SubharmonizerState>(state);
}

// 영점 교차 분주(UE FSubharmonizer)다: Subharmonic 모드는 S + 1 교차마다 극성을 뒤집어 입력/(S +
// 1), Octaver 모드는 교차 수의 비트 S로 입력/2^S다.
float NextSubharmonic(SubharmonizerState& sub, float input, uint32 subharmonic,
                      bool octaver) noexcept {
    const bool sign = input > 0.0f;
    const bool crossed = sign != sub.lastSign;
    sub.lastSign = sign;
    if (octaver) {
        const uint32 mask = (1u << (subharmonic + 1)) - 1u;
        if (crossed) {
            sub.count = (sub.count + 1) & mask;
        }

        return (sub.count & (1u << subharmonic)) != 0 ? 1.0f : -1.0f;
    }

    if (crossed) {
        sub.count = (sub.count + 1) % (subharmonic + 1);
        if (sub.count == 0) {
            sub.polarity = !sub.polarity;
        }
    }

    return sub.polarity ? 1.0f : -1.0f;
}

void ExecuteSubharmonizer(void* state, const SoundNodeContext& context) noexcept {
    SubharmonizerState& sub = *static_cast<SubharmonizerState*>(state);
    const uint32 rate = context.environment->mixRate;
    const float nyquist = static_cast<float>(rate) * 0.5f;
    float frequency = context.FloatIn(1);
    frequency = frequency < MinSubharmonicFrequency ? MinSubharmonicFrequency
                                                    : (frequency > nyquist ? nyquist : frequency);
    const float gainPin = context.FloatIn(2);
    const float gain = gainPin > 0.0f ? gainPin : 0.0f;
    int32 subharmonicPin = context.IntIn(3);
    subharmonicPin = subharmonicPin < 1
                         ? 1
                         : (subharmonicPin > MaxSubharmonic ? MaxSubharmonic : subharmonicPin);
    const auto subharmonic = static_cast<uint32>(subharmonicPin);
    const bool octaver = context.BoolIn(4);
    // 출력 필터 나눗수는 늘 자른 S로 모드에 맞게(UE는 자르지 않은 핀·경로마다 다른 나눗수·HP 빠뜨림
    // — 고침).
    const float divisor =
        octaver ? static_cast<float>(1u << subharmonic) : static_cast<float>(subharmonic + 1);
    const float highPass = frequency * SubharmonicHighPassRatio > MinSubharmonicFrequency
                               ? frequency * SubharmonicHighPassRatio
                               : MinSubharmonicFrequency;
    sub.inputLowPass.SetParameters(audio::BiquadType::ButterworthLowpass, rate, frequency,
                                   SubharmonicFilterBandwidth, 0.0f);
    sub.outputLowPass.SetParameters(audio::BiquadType::ButterworthLowpass, rate,
                                    frequency / divisor, SubharmonicFilterBandwidth, 0.0f);
    sub.outputHighPass.SetParameters(audio::BiquadType::ButterworthHighpass, rate,
                                     highPass / divisor, SubharmonicFilterBandwidth, 0.0f);
    if (!sub.started) {
        sub.started = true;
        sub.previousGain = gain;
    }

    const audio::EnvelopeDetector detector = audio::MakeEnvelopeDetector(
        rate, SubharmonicAttackMs, SubharmonicReleaseMs, audio::EnvelopePeakMode::Peak, true);
    const float* in = context.AudioIn(0);
    float* out = context.AudioOut(0);
    // 입력 LP를 출력 칸에서 제자리로 거친 뒤 분주한다.
    platform::MemoryCopy(out, in, static_cast<usize>(context.frames) * sizeof(float));
    audio::PlanarView view;
    view.channelCount = 1;
    view.frameCount = context.frames;
    view.channels[0] = out;
    sub.inputLowPass.Process(view);
    for (uint32 frame = 0; frame < context.frames; ++frame) {
        out[frame] = NextSubharmonic(sub, out[frame], subharmonic, octaver);
    }

    sub.outputLowPass.Process(view);
    sub.outputHighPass.Process(view);
    // 원 입력 엔벌로프 × 블록 안 선형 이득(UE ArrayFade — 끝 값은 다음 블록 첫 frame).
    const float step = (gain - sub.previousGain) / static_cast<float>(context.frames);
    for (uint32 frame = 0; frame < context.frames; ++frame) {
        const float envelope = audio::NextEnvelope(detector, sub.envelope, in[frame]);
        out[frame] *= envelope * (sub.previousGain + step * static_cast<float>(frame));
    }

    sub.previousGain = gain;
}

} // namespace

const SoundNodeType DiffuserNode{
    "Sound.Diffuser",   1, &DescribeDiffuser, &DiffuserStateBytes, &InitDiffuser, &ExecuteDiffuser,
    &CopySoundNodeState};

const SoundNodeType DelayPitchShiftNode{"Sound.DelayPitchShift", 1,
                                        &DescribePitchShift,     &PitchShiftStateBytes,
                                        &InitPitchShift,         &ExecutePitchShift,
                                        &CopySoundNodeState};

const SoundNodeType SubharmonizerNode{"Sound.Subharmonizer",  1,
                                      &DescribeSubharmonizer, &SubharmonizerStateBytes,
                                      &InitSubharmonizer,     &ExecuteSubharmonizer,
                                      &CopySoundNodeState};

} // namespace rocks::soundgraph::nodes
