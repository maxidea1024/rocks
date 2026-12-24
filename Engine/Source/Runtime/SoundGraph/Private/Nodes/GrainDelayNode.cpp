#include "DelayLine.h"
#include "OscillatorShapes.h"
#include "SoundNodeList.h"
#include "SoundNodeValues.h"

#include <Audio/DynamicsProcessor.h>
#include <Core/Move.h>
#include <Platform/PlatformMath.h>

// Grain Delay 노드다(Docs/Design/AudioSystem 3.57.40절 f6c2 — UE MetasoundGrainDelayNode·
// Audio::Grain::FGrainDelay·FTapDelayPitchShifter·GrainEnvelope, 결함 여섯 고침).
//
// - trigger frame에서 grain을 만든다(가득 차면 버림). grain마다 envelope 표(1024점) 이득 × 두 탭
//   pitch shifter(창 L = clamp(grain 길이, 10, 100) ms)를 더하고 합을 limiter(노드 자원)에 넣는다.
// - 입력에 Feedback × 앞 표본 출력(limiter 뒤)을 더해 지연선에 쓴다.
// - 설정 floats[0] = 최대 지연(초 — SoundGrainDelayProperties, 0 이하면 2).
namespace rocks::soundgraph::nodes {

namespace {

enum class GrainEnvelopeType : int32 {
    Gaussian = 0,
    Triangle = 1,
    DownwardTriangle = 2,
    UpwardTriangle = 3,
    ExponentialDecay = 4,
    ExponentialAttack = 5
};

constexpr int32 LastGrainEnvelope = static_cast<int32>(GrainEnvelopeType::ExponentialAttack);
constexpr uint32 GrainEnvelopePoints = 1024;
// grain 상한(UE DSP 범위 — 노드 핀은 1000이지만 DSP가 100으로 자른다).
constexpr uint32 MaxGrainVoices = 100;
constexpr int32 DefaultGrainCount = 16;
constexpr float DefaultGrainDelayMs = 128.0f;
constexpr float DefaultGrainDurationMs = 128.0f;
constexpr float DefaultGrainMaxDelaySeconds = 2.0f;
// 반음 범위 ±12 × 6옥타브(UE MaxAbsPitchShiftInOctaves)다.
constexpr double GrainSemitonesPerOctave = 12.0;
constexpr double MaxGrainSemitones = 72.0;
// 되먹임 상한(UE DSP 범위 — 노드 핀은 1)이다.
constexpr float MaxGrainFeedback = 0.95f;
// pitch shifter 창 범위(ms — UE FTapDelayPitchShifter Min·MaxDelayLength)다.
constexpr double GrainWindowMinMs = 10.0;
constexpr double GrainWindowMaxMs = 100.0;
// 지연선 여유(UE (MaxDelayLength + 1) ms)다.
constexpr double GrainLineExtraSeconds = 0.101;
constexpr double GrainMillisecondsPerSecond = 1000.0;
constexpr double GrainHalfTurn = 0.5;
// Gaussian 표 폭(σ = 0.3·(N − 1)/2 — UE)이다.
constexpr double GrainGaussianWidth = 0.3;
constexpr double GrainEnvelopePower = 4.0;
// limiter(UE FGrainDelay::InitDynamicsProcessor)다.
constexpr float GrainLimiterLookaheadMs = 3.0f;
constexpr float GrainLimiterAttackMs = 0.0f;
constexpr float GrainLimiterReleaseMs = 10.0f;
constexpr float GrainLimiterThresholdDb = -6.0f;
constexpr float GrainLimiterKneeDb = 3.0f;

// 입력 핀 번호다.
constexpr uint32 GrainSpawnPin = 1;
constexpr uint32 GrainDelayPin = 2;
constexpr uint32 GrainDelayRangePin = 3;
constexpr uint32 GrainDurationPin = 4;
constexpr uint32 GrainDurationRangePin = 5;
constexpr uint32 GrainPitchPin = 6;
constexpr uint32 GrainPitchRangePin = 7;
constexpr uint32 GrainEnvelopePin = 8;
constexpr uint32 GrainCountPin = 9;
constexpr uint32 GrainFeedbackPin = 10;

struct GrainVoice {
    uint32 rendered = 0;
    uint32 duration = 1;
    double tapMs = 0.0;
    double windowMs = GrainWindowMinMs;
    double phase = 0.0;
    // grain마다 뽑은 반음(무작위 몫 포함 — 기준 반음이 바뀌면 다시 곱한다, UE 재조정).
    double randomSemitones = 0.0;
};

struct GrainDelayResource {
    audio::DynamicsProcessor limiter;
};

struct GrainDelayState {
    GrainDelayState(uint64 seed, uint32 node) noexcept : random(seed, SoundNodeRandomStream(node)) {
    }

    DelayLine line;
    RandomStream random;
    audio::DynamicsProcessor* limiter = nullptr;
    int32 envelopeType = -1;
    uint32 active = 0;
    float last = 0.0f;
    float envelope[GrainEnvelopePoints] = {};
    GrainVoice grains[MaxGrainVoices];
    // 지연선 표본이 뒤따른다.
};

float GrainMaxSeconds(const SoundNodeSettings& settings) noexcept {
    return DelayLineMaxSeconds(settings.floats[0], DefaultGrainMaxDelaySeconds);
}

uint32 GrainCapacity(const SoundNodeSettings& settings, uint32 rate) noexcept {
    return DelayLineCapacity(static_cast<double>(GrainMaxSeconds(settings)) +
                                 GrainLineExtraSeconds + 1.0 / static_cast<double>(rate),
                             rate);
}

float* GrainSamples(GrainDelayState& state) noexcept {
    return reinterpret_cast<float*>(&state + 1);
}

Result<void> DescribeGrainDelay(const SoundNodeSettings&, SoundNodeLayout& layout) noexcept {
    layout.AddInput("In Audio", SoundPinType::Audio);
    layout.AddInput("Grain Spawn", SoundPinType::Trigger);
    layout.AddInput("Grain Delay", SoundPinType::Float, SoundValue::Float(DefaultGrainDelayMs));
    layout.AddInput("Grain Delay Range", SoundPinType::Float, SoundValue::Float(0.0f));
    layout.AddInput("Grain Duration", SoundPinType::Float,
                    SoundValue::Float(DefaultGrainDurationMs));
    layout.AddInput("Grain Duration Range", SoundPinType::Float, SoundValue::Float(0.0f));
    layout.AddInput("Pitch Shift", SoundPinType::Float, SoundValue::Float(0.0f));
    layout.AddInput("Pitch Shift Range", SoundPinType::Float, SoundValue::Float(0.0f));
    layout.AddInput("Grain Envelope", SoundPinType::Int,
                    SoundValue::Int(static_cast<int32>(GrainEnvelopeType::Gaussian)));
    layout.AddInput("Max Grain Count", SoundPinType::Int, SoundValue::Int(DefaultGrainCount));
    layout.AddInput("Feedback Amount", SoundPinType::Float, SoundValue::Float(0.0f));
    layout.AddOutput("Out Audio", SoundPinType::Audio);
    return Result<void>::Success();
}

usize GrainDelayStateBytes(const SoundNodeSettings& settings,
                           const SoundNodeEnvironment& environment) noexcept {
    return sizeof(GrainDelayState) +
           static_cast<usize>(GrainCapacity(settings, environment.mixRate)) * sizeof(float);
}

usize GrainDelayResourceBytes(const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    return sizeof(GrainDelayResource);
}

Result<void> CreateGrainDelayResource(void* resource, const SoundNodeSettings&,
                                      const SoundNodeEnvironment& environment,
                                      Allocator& allocator) noexcept {
    GrainDelayResource& created = *ConstructAt<GrainDelayResource>(resource);
    audio::DynamicsSettings limiter;
    limiter.mode = audio::DynamicsMode::Limiter;
    limiter.peakMode = audio::EnvelopePeakMode::Peak;
    limiter.lookaheadMs = GrainLimiterLookaheadMs;
    limiter.attackMs = GrainLimiterAttackMs;
    limiter.releaseMs = GrainLimiterReleaseMs;
    limiter.thresholdDb = GrainLimiterThresholdDb;
    limiter.kneeBandwidthDb = GrainLimiterKneeDb;
    limiter.analogMode = false;
    auto made = audio::DynamicsProcessor::TryCreate(environment.mixRate, 1u, limiter, allocator);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    created.limiter = Move(made.Value());
    return Result<void>::Success();
}

void DestroyGrainDelayResource(void* resource) noexcept {
    static_cast<GrainDelayResource*>(resource)->~GrainDelayResource();
}

void InitGrainDelay(void* state, const SoundNodeSettings& settings,
                    const SoundNodeEnvironment& environment) noexcept {
    GrainDelayState& grain =
        *ConstructAt<GrainDelayState>(state, environment.seed, environment.node);
    InitDelayLine(grain.line, GrainSamples(grain), GrainCapacity(settings, environment.mixRate));
    if (environment.resource != nullptr) {
        grain.limiter = &static_cast<GrainDelayResource*>(environment.resource)->limiter;
        grain.limiter->Reset();
    }
}

// envelope 표(UE GrainEnvelope 식 — N = 1024)를 만든다.
void BuildGrainEnvelope(float* table, GrainEnvelopeType type) noexcept {
    const double last = static_cast<double>(GrainEnvelopePoints - 1);
    const double half = GrainHalfTurn * last;
    const double sigma = GrainGaussianWidth * last * GrainHalfTurn;
    for (uint32 index = 0; index < GrainEnvelopePoints; ++index) {
        const double n = static_cast<double>(index);
        double value = 0.0;
        switch (type) {
        case GrainEnvelopeType::Gaussian: {
            const double x = (n - half) / sigma;
            value = platform::PlatformMath::Exp(-GrainHalfTurn * x * x);
            break;
        }
        case GrainEnvelopeType::Triangle: {
            const double x = (n - half) / half;
            value = 1.0 - (x < 0.0 ? -x : x);
            break;
        }
        case GrainEnvelopeType::DownwardTriangle:
            value = 1.0 - n / last;
            break;
        case GrainEnvelopeType::UpwardTriangle:
            value = n / last;
            break;
        case GrainEnvelopeType::ExponentialDecay:
            value = platform::PlatformMath::Pow(1.0 - n / last, GrainEnvelopePower);
            break;
        case GrainEnvelopeType::ExponentialAttack:
            value = platform::PlatformMath::Pow(n / last, GrainEnvelopePower);
            break;
        }

        table[index] = static_cast<float>(value);
    }
}

// 표 보간이다(UE GetValue — 다음 칸은 끝 칸 1023으로 자른다: UE는 N으로 잘라 끝 밖을 읽을 수 있다).
float GrainEnvelopeAt(const float* table, double fraction) noexcept {
    const double position = fraction * static_cast<double>(GrainEnvelopePoints - 1);
    const auto index = static_cast<uint32>(position);
    const uint32 next = index + 1 < GrainEnvelopePoints ? index + 1 : GrainEnvelopePoints - 1;
    const auto alpha = static_cast<float>(position - static_cast<double>(index));
    return table[index] + (table[next] - table[index]) * alpha;
}

double GrainRandomRange(RandomStream& random, double range) noexcept {
    const double half = GrainHalfTurn * range;
    return -half + 2.0 * half * static_cast<double>(random.NextFloat01());
}

double ClampGrain(double value, double low, double high) noexcept {
    return value < low ? low : (value > high ? high : value);
}

// 블록마다 읽는 grain 값이다.
struct GrainParameters {
    double delayMs;
    double delayRange;
    double durationMs;
    double durationRange;
    double pitchRange;
    double maximumMs;
    uint32 maxGrains;
};

// grain 하나를 만든다(무작위는 grain마다 — UE는 블록마다 한 번: 고침). 뽑는 순서는 UE와 같다(길이·
// 지연·음높이). 가득 차면 버린다(UE).
void SpawnGrain(GrainDelayState& grain, const GrainParameters& parameters, uint32 rate) noexcept {
    const double durationMs =
        ClampGrain(parameters.durationMs + GrainRandomRange(grain.random, parameters.durationRange),
                   0.0, parameters.maximumMs);
    const double delayMs =
        ClampGrain(parameters.delayMs + GrainRandomRange(grain.random, parameters.delayRange), 0.0,
                   parameters.maximumMs);
    const double randomSemitones = GrainRandomRange(grain.random, parameters.pitchRange);
    if (grain.active >= parameters.maxGrains) {
        return;
    }

    GrainVoice& voice = grain.grains[grain.active++];
    const auto frames = static_cast<uint32>(durationMs / GrainMillisecondsPerSecond * rate);
    voice.rendered = 0;
    voice.duration = frames > 1 ? frames : 1;
    voice.tapMs = delayMs;
    voice.windowMs = ClampGrain(GrainMillisecondsPerSecond * voice.duration / rate,
                                GrainWindowMinMs, GrainWindowMaxMs);
    // 재사용 grain의 위상도 처음부터(UE는 묵은 위상을 남긴다 — 고침).
    voice.phase = 0.0;
    voice.randomSemitones = randomSemitones;
}

// 한 frame: 쓰고, grain마다 두 탭(방금 쓴 표본 기준 — UE는 전진 뒤 읽어 지연 0이 가장 오래된 칸:
// 고침)을 더하고, limiter를 거친다.
float RenderGrainFrame(GrainDelayState& grain, float* samples, float input, float feedback,
                       double basePitch, uint32 rate) noexcept {
    WriteDelayLine(grain.line, samples, input + feedback * grain.last);
    const double framesPerMs = static_cast<double>(rate) / GrainMillisecondsPerSecond;
    float sum = 0.0f;
    uint32 index = grain.active;
    while (index > 0) {
        --index;
        GrainVoice& voice = grain.grains[index];
        const double fraction = static_cast<double>(voice.rendered) / voice.duration;
        const float gain = GrainEnvelopeAt(grain.envelope, fraction < 1.0 ? fraction : 1.0);
        // 반음은 한 번만 곱한다(UE는 기준 2^(p/12) × 2^((p + 무작위)/12) — 고침).
        const double semitones =
            ClampGrain(basePitch + voice.randomSemitones, -MaxGrainSemitones, MaxGrainSemitones);
        const double ratio = platform::PlatformMath::Pow(2.0, semitones / GrainSemitonesPerOctave);
        const double window = voice.windowMs > 1.0 ? voice.windowMs : 1.0;
        const double increment =
            (1.0 - ratio) / (window / GrainMillisecondsPerSecond) / static_cast<double>(rate);
        const double first = voice.phase;
        double second = first + GrainHalfTurn;
        second -= platform::PlatformMath::Floor(second);
        const double firstGain = platform::PlatformMath::Cos(OscPi * (first - GrainHalfTurn));
        const double secondGain = platform::PlatformMath::Cos(OscPi * (second - GrainHalfTurn));
        double phase = first + increment;
        if (phase > 1.0) {
            phase -= platform::PlatformMath::Floor(phase);
        } else if (phase < 0.0) {
            phase = 1.0 - (-phase - platform::PlatformMath::Floor(-phase));
        }

        voice.phase = phase;
        const float tapped = static_cast<float>(
            firstGain * ReadDelayLine(grain.line, samples,
                                      (voice.tapMs + voice.windowMs * first) * framesPerMs) +
            secondGain * ReadDelayLine(grain.line, samples,
                                       (voice.tapMs + voice.windowMs * second) * framesPerMs));
        sum += gain * tapped;
        ++voice.rendered;
        if (voice.rendered >= voice.duration) {
            grain.grains[index] = grain.grains[grain.active - 1];
            --grain.active;
        }
    }

    AdvanceDelayLine(grain.line);
    if (grain.limiter != nullptr) {
        audio::PlanarView view;
        view.channelCount = 1;
        view.frameCount = 1;
        view.channels[0] = &sum;
        grain.limiter->Process(view);
    }

    grain.last = sum;
    return sum;
}

void ExecuteGrainDelay(void* state, const SoundNodeContext& context) noexcept {
    GrainDelayState& grain = *static_cast<GrainDelayState*>(state);
    float* samples = GrainSamples(grain);
    const uint32 rate = context.environment->mixRate;
    int32 envelope = context.IntIn(GrainEnvelopePin);
    envelope = envelope < 0 ? 0 : (envelope > LastGrainEnvelope ? LastGrainEnvelope : envelope);
    if (envelope != grain.envelopeType) {
        grain.envelopeType = envelope;
        BuildGrainEnvelope(grain.envelope, static_cast<GrainEnvelopeType>(envelope));
    }

    GrainParameters parameters;
    parameters.maximumMs =
        static_cast<double>(GrainMaxSeconds(*context.settings)) * GrainMillisecondsPerSecond;
    parameters.delayMs = ClampGrain(context.FloatIn(GrainDelayPin), 0.0, parameters.maximumMs);
    parameters.delayRange = context.FloatIn(GrainDelayRangePin);
    parameters.durationMs = context.FloatIn(GrainDurationPin);
    parameters.durationRange = context.FloatIn(GrainDurationRangePin);
    parameters.pitchRange = context.FloatIn(GrainPitchRangePin);
    const int32 count = context.IntIn(GrainCountPin);
    parameters.maxGrains =
        count < 1 ? 1u
                  : (count > static_cast<int32>(MaxGrainVoices) ? MaxGrainVoices
                                                                : static_cast<uint32>(count));
    const double basePitch =
        ClampGrain(context.FloatIn(GrainPitchPin), -MaxGrainSemitones, MaxGrainSemitones);
    const auto feedback = static_cast<float>(
        ClampGrain(context.FloatIn(GrainFeedbackPin), 0.0, static_cast<double>(MaxGrainFeedback)));
    const float* in = context.AudioIn(0);
    float* out = context.AudioOut(0);
    const auto render = [&](uint32 from, uint32 to) noexcept {
        for (uint32 frame = from; frame < to; ++frame) {
            out[frame] = RenderGrainFrame(grain, samples, in[frame], feedback, basePitch, rate);
        }
    };

    // trigger frame은 grain을 만든 뒤 한 번만 처리한다(UE는 끝 포함 구간으로 두 번 — 고침).
    context.TriggerIn(GrainSpawnPin)
        .ExecuteBlock(context.frames, render, [&](uint32 from, uint32 to) noexcept {
            SpawnGrain(grain, parameters, rate);
            render(from, to);
        });
}

void CarryGrainDelay(SoundNodeCarry& carry) noexcept {
    audio::DynamicsProcessor* limiter = carry.To<GrainDelayState>().limiter;
    carry.CopyState();
    carry.To<GrainDelayState>().limiter = limiter;
    if (limiter != nullptr && carry.From<GrainDelayState>().limiter != nullptr) {
        limiter->CopyStateFrom(*carry.From<GrainDelayState>().limiter);
    }
}

} // namespace

const SoundNodeType GrainDelayNode{"Sound.GrainDelay",
                                   1,
                                   &DescribeGrainDelay,
                                   &GrainDelayStateBytes,
                                   &InitGrainDelay,
                                   &ExecuteGrainDelay,
                                   &CarryGrainDelay,
                                   nullptr,
                                   nullptr,
                                   &GrainDelayResourceBytes,
                                   &CreateGrainDelayResource,
                                   &DestroyGrainDelayResource};

} // namespace rocks::soundgraph::nodes
