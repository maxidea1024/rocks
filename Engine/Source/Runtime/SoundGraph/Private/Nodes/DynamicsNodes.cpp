#include "SoundNodeList.h"

#include <Audio/DynamicsProcessor.h>
#include <Core/Move.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>

// Compressor·Limiter 노드다(Docs/Design/AudioSystem 3.57.41절 f6d — UE MetasoundCompressorNode·
// MetasoundLimiterNode, 처리기는 Rocks DynamicsProcessor를 노드 자원으로).
namespace rocks::soundgraph::nodes {

namespace {

constexpr double DynamicsMillisecondsPerSecond = 1000.0;
// lookahead 상한(ms — UE MaxLookaheadMsec, 처리기 링도 같다)이다.
constexpr double MaxCompressorLookaheadMs = 100.0;
constexpr float DefaultCompressorRatio = 1.5f;
constexpr float DefaultCompressorThreshold = -6.0f;
constexpr double DefaultCompressorAttack = 0.01;
constexpr double DefaultCompressorRelease = 0.1;
constexpr double DefaultCompressorLookahead = 0.01;
constexpr float DefaultCompressorKnee = 10.0f;
constexpr int32 LastCompressorEnvelopeMode =
    static_cast<int32>(audio::EnvelopePeakMode::RootMeanSquared);
constexpr double DefaultLimiterRelease = 0.1;
// Limiter 고정 lookahead(UE 노드가 정하지 않아 쓰는 처리기 기본값)다.
constexpr float LimiterLookaheadMs = 10.0f;
constexpr float LimiterHardKneeDb = 0.0f;
constexpr float LimiterSoftKneeDb = 10.0f;

// 노드 자원: 모노 처리기다.
struct DynamicsNodeResource {
    audio::DynamicsProcessor processor;
};

usize DynamicsNodeResourceBytes(const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    return sizeof(DynamicsNodeResource);
}

void DestroyDynamicsNodeResource(void* resource) noexcept {
    static_cast<DynamicsNodeResource*>(resource)->~DynamicsNodeResource();
}

Result<void> CreateDynamicsNodeResource(void* resource, const audio::DynamicsSettings& settings,
                                        uint32 rate, Allocator& allocator) noexcept {
    DynamicsNodeResource& created = *ConstructAt<DynamicsNodeResource>(resource);
    auto made = audio::DynamicsProcessor::TryCreate(rate, 1u, settings, allocator);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    created.processor = Move(made.Value());
    return Result<void>::Success();
}

float ClampDynamicsMs(double seconds, double maximum) noexcept {
    const double ms = seconds * DynamicsMillisecondsPerSecond;
    return static_cast<float>(ms < 0.0 ? 0.0 : (ms > maximum ? maximum : ms));
}

bool SameDynamicsSettings(const audio::DynamicsSettings& a,
                          const audio::DynamicsSettings& b) noexcept {
    return a.mode == b.mode && a.peakMode == b.peakMode && a.lookaheadMs == b.lookaheadMs &&
           a.attackMs == b.attackMs && a.releaseMs == b.releaseMs &&
           a.thresholdDb == b.thresholdDb && a.ratio == b.ratio &&
           a.kneeBandwidthDb == b.kneeBandwidthDb && a.inputGainDb == b.inputGainDb &&
           a.analogMode == b.analogMode;
}

// 바뀐 때만 처리기 설정을 바꾼다(UE). 비유한 값 등으로 처리기가 거부하면 앞 설정을 쓴다.
void ApplyDynamicsSettings(audio::DynamicsProcessor& processor,
                           const audio::DynamicsSettings& settings) noexcept {
    if (!SameDynamicsSettings(processor.Settings(), settings)) {
        (void)processor.SetSettings(settings);
    }
}

// --- Compressor ---

// 입력 핀 번호다(사이드체인 변형은 Knee 뒤에 Sidechain이 끼어 뒤가 하나씩 밀린다 — UE 순서).
struct CompressorPins {
    uint32 bypass = 0;
    uint32 audio = 1;
    uint32 ratio = 2;
    uint32 threshold = 3;
    uint32 attack = 4;
    uint32 release = 5;
    uint32 lookahead = 6;
    uint32 knee = 7;
    uint32 sidechain = 8;
    uint32 mode;
    uint32 analog;
    uint32 upwards;
    uint32 mix;
};

CompressorPins CompressorPinsFor(bool sidechain) noexcept {
    CompressorPins pins;
    const uint32 next = sidechain ? 9u : 8u;
    pins.mode = next;
    pins.analog = next + 1;
    pins.upwards = next + 2;
    pins.mix = next + 3;
    return pins;
}

bool CompressorSidechain(const SoundNodeSettings& settings) noexcept {
    return settings.ints[0] != 0;
}

uint32 CompressorDryCapacity(uint32 rate) noexcept {
    return static_cast<uint32>(
               platform::PlatformMath::Ceil(MaxCompressorLookaheadMs * static_cast<double>(rate) /
                                            DynamicsMillisecondsPerSecond)) +
           1u;
}

struct CompressorState {
    audio::DynamicsProcessor* processor = nullptr;
    uint32 dryCapacity = 0;
    uint32 dryWrite = 0;
    // dry 지연 링 표본이 뒤따른다.
};

float* CompressorDry(CompressorState& state) noexcept {
    return reinterpret_cast<float*>(&state + 1);
}

Result<void> DescribeCompressor(const SoundNodeSettings& settings,
                                SoundNodeLayout& layout) noexcept {
    if (settings.ints[0] < 0 || settings.ints[0] > 1) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    layout.AddInput("Bypass", SoundPinType::Bool, SoundValue::Bool(false));
    layout.AddInput("Audio", SoundPinType::Audio);
    layout.AddInput("Ratio", SoundPinType::Float, SoundValue::Float(DefaultCompressorRatio));
    layout.AddInput("Threshold dB", SoundPinType::Float,
                    SoundValue::Float(DefaultCompressorThreshold));
    layout.AddInput("Attack Time", SoundPinType::Time, SoundValue::Time(DefaultCompressorAttack));
    layout.AddInput("Release Time", SoundPinType::Time, SoundValue::Time(DefaultCompressorRelease));
    layout.AddInput("Lookahead Time", SoundPinType::Time,
                    SoundValue::Time(DefaultCompressorLookahead));
    layout.AddInput("Knee", SoundPinType::Float, SoundValue::Float(DefaultCompressorKnee));
    if (CompressorSidechain(settings)) {
        layout.AddInput("Sidechain", SoundPinType::Audio);
    }

    layout.AddInput("Envelope Mode", SoundPinType::Int,
                    SoundValue::Int(static_cast<int32>(audio::EnvelopePeakMode::Peak)));
    layout.AddInput("Analog Mode", SoundPinType::Bool, SoundValue::Bool(true));
    layout.AddInput("Upwards Mode", SoundPinType::Bool, SoundValue::Bool(false));
    layout.AddInput("Wet/Dry", SoundPinType::Float, SoundValue::Float(1.0f));
    // 문서 핀 키는 노드 안에서 유일하다(UE 출력은 "Audio").
    layout.AddOutput("Out", SoundPinType::Audio);
    layout.AddOutput("Gain Envelope", SoundPinType::Audio);
    return Result<void>::Success();
}

usize CompressorStateBytes(const SoundNodeSettings&,
                           const SoundNodeEnvironment& environment) noexcept {
    return sizeof(CompressorState) +
           static_cast<usize>(CompressorDryCapacity(environment.mixRate)) * sizeof(float);
}

audio::DynamicsSettings CompressorDefaults() noexcept {
    audio::DynamicsSettings settings;
    settings.mode = audio::DynamicsMode::Compressor;
    settings.peakMode = audio::EnvelopePeakMode::Peak;
    settings.lookaheadMs =
        static_cast<float>(DefaultCompressorLookahead * DynamicsMillisecondsPerSecond);
    settings.attackMs = static_cast<float>(DefaultCompressorAttack * DynamicsMillisecondsPerSecond);
    settings.releaseMs =
        static_cast<float>(DefaultCompressorRelease * DynamicsMillisecondsPerSecond);
    settings.thresholdDb = DefaultCompressorThreshold;
    settings.ratio = DefaultCompressorRatio;
    settings.kneeBandwidthDb = DefaultCompressorKnee;
    settings.analogMode = true;
    return settings;
}

Result<void> CreateCompressorResource(void* resource, const SoundNodeSettings&,
                                      const SoundNodeEnvironment& environment,
                                      Allocator& allocator) noexcept {
    return CreateDynamicsNodeResource(resource, CompressorDefaults(), environment.mixRate,
                                      allocator);
}

void InitCompressor(void* state, const SoundNodeSettings&,
                    const SoundNodeEnvironment& environment) noexcept {
    // 처리기는 노드 자원이다(인스턴스가 늘 만든다 — 없으면 계약 위반).
    ROCKS_ASSERT(environment.resource != nullptr);
    CompressorState& compressor = *ConstructAt<CompressorState>(state);
    compressor.processor = &static_cast<DynamicsNodeResource*>(environment.resource)->processor;
    compressor.processor->Reset();
    compressor.dryCapacity = CompressorDryCapacity(environment.mixRate);
    float* dry = CompressorDry(compressor);
    for (uint32 index = 0; index < compressor.dryCapacity; ++index) {
        dry[index] = 0.0f;
    }
}

void ExecuteCompressor(void* state, const SoundNodeContext& context) noexcept {
    CompressorState& compressor = *static_cast<CompressorState*>(state);
    audio::DynamicsProcessor& processor = *compressor.processor;
    const bool sidechain = CompressorSidechain(*context.settings);
    const CompressorPins pins = CompressorPinsFor(sidechain);
    audio::DynamicsSettings settings = processor.Settings();
    settings.mode = context.BoolIn(pins.upwards) ? audio::DynamicsMode::UpwardsCompressor
                                                 : audio::DynamicsMode::Compressor;
    int32 mode = context.IntIn(pins.mode);
    mode = mode < 0 ? 0 : (mode > LastCompressorEnvelopeMode ? LastCompressorEnvelopeMode : mode);
    settings.peakMode = static_cast<audio::EnvelopePeakMode>(mode);
    settings.ratio = context.FloatIn(pins.ratio) > 1.0f ? context.FloatIn(pins.ratio) : 1.0f;
    settings.thresholdDb = context.FloatIn(pins.threshold);
    settings.attackMs = ClampDynamicsMs(context.TimeIn(pins.attack), NumericLimits<float>::Max());
    settings.releaseMs = ClampDynamicsMs(context.TimeIn(pins.release), NumericLimits<float>::Max());
    settings.lookaheadMs =
        ClampDynamicsMs(context.TimeIn(pins.lookahead), MaxCompressorLookaheadMs);
    // 음수 knee는 0(처리기 검증 — UE에서도 knee 없음과 같다).
    settings.kneeBandwidthDb =
        context.FloatIn(pins.knee) > 0.0f ? context.FloatIn(pins.knee) : 0.0f;
    // Analog Mode를 처리기에 넘긴다(UE는 넘기지 않는다 — 고침).
    settings.analogMode = context.BoolIn(pins.analog);
    ApplyDynamicsSettings(processor, settings);

    float mix = context.FloatIn(pins.mix);
    mix = mix < 0.0f ? 0.0f : (mix > 1.0f ? 1.0f : mix);
    const bool bypass = context.BoolIn(pins.bypass);
    const float* in = context.AudioIn(pins.audio);
    float* out = context.AudioOut(0);
    float* envelope = context.AudioOut(1);
    if (!bypass) {
        platform::MemoryCopy(out, in, static_cast<usize>(context.frames) * sizeof(float));
        audio::PlanarView view;
        view.channelCount = 1;
        view.frameCount = context.frames;
        view.channels[0] = out;
        audio::PlanarView gains = view;
        gains.channels[0] = envelope;
        if (sidechain) {
            audio::PlanarConstView key;
            key.channelCount = 1;
            key.frameCount = context.frames;
            key.channels[0] = context.AudioIn(pins.sidechain);
            processor.Process(view, &key, &gains);
        } else {
            processor.Process(view, nullptr, &gains);
        }
    }

    // dry는 처리기 lookahead frame만큼 지연한다(UE는 ms·fs/1000을 잘라 1 frame 어긋날 수 있다 —
    // 처리기 값 그대로: 고침). Bypass도 dry 지연을 거쳐 지연이 튀지 않는다(UE는 지연 없는 복사 —
    // 고침), 그동안 처리기는 멈추고 Gain Envelope은 1이다(UE 0).
    float* dry = CompressorDry(compressor);
    const uint32 delay = processor.LookaheadFrames() < compressor.dryCapacity
                             ? processor.LookaheadFrames()
                             : compressor.dryCapacity - 1;
    for (uint32 frame = 0; frame < context.frames; ++frame) {
        dry[compressor.dryWrite] = in[frame];
        uint32 read = compressor.dryWrite + compressor.dryCapacity - delay;
        read = read >= compressor.dryCapacity ? read - compressor.dryCapacity : read;
        const float delayed = dry[read];
        compressor.dryWrite =
            compressor.dryWrite + 1 == compressor.dryCapacity ? 0 : compressor.dryWrite + 1;
        if (bypass) {
            out[frame] = delayed;
            envelope[frame] = 1.0f;
        } else {
            out[frame] = out[frame] * mix + delayed * (1.0f - mix);
        }
    }
}

// --- Limiter ---

enum class LimiterKnee : int32 {
    Hard = 0,
    Soft = 1
};

audio::DynamicsSettings LimiterDefaults() noexcept {
    audio::DynamicsSettings settings;
    settings.mode = audio::DynamicsMode::Limiter;
    settings.peakMode = audio::EnvelopePeakMode::Peak;
    settings.lookaheadMs = LimiterLookaheadMs;
    settings.attackMs = 0.0f;
    settings.releaseMs = static_cast<float>(DefaultLimiterRelease * DynamicsMillisecondsPerSecond);
    settings.thresholdDb = 0.0f;
    settings.kneeBandwidthDb = LimiterHardKneeDb;
    settings.analogMode = true;
    return settings;
}

Result<void> DescribeLimiter(const SoundNodeSettings&, SoundNodeLayout& layout) noexcept {
    layout.AddInput("Audio", SoundPinType::Audio);
    layout.AddInput("Input Gain dB", SoundPinType::Float, SoundValue::Float(0.0f));
    layout.AddInput("Threshold dB", SoundPinType::Float, SoundValue::Float(0.0f));
    layout.AddInput("Release Time", SoundPinType::Time, SoundValue::Time(DefaultLimiterRelease));
    layout.AddInput("Knee", SoundPinType::Int,
                    SoundValue::Int(static_cast<int32>(LimiterKnee::Hard)));
    layout.AddOutput("Out", SoundPinType::Audio);
    return Result<void>::Success();
}

struct LimiterState {
    audio::DynamicsProcessor* processor = nullptr;
};

usize LimiterStateBytes(const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    return sizeof(LimiterState);
}

Result<void> CreateLimiterResource(void* resource, const SoundNodeSettings&,
                                   const SoundNodeEnvironment& environment,
                                   Allocator& allocator) noexcept {
    return CreateDynamicsNodeResource(resource, LimiterDefaults(), environment.mixRate, allocator);
}

void InitLimiter(void* state, const SoundNodeSettings&,
                 const SoundNodeEnvironment& environment) noexcept {
    ROCKS_ASSERT(environment.resource != nullptr);
    LimiterState& limiter = *ConstructAt<LimiterState>(state);
    limiter.processor = &static_cast<DynamicsNodeResource*>(environment.resource)->processor;
    limiter.processor->Reset();
}

void ExecuteLimiter(void* state, const SoundNodeContext& context) noexcept {
    audio::DynamicsProcessor& processor = *static_cast<LimiterState*>(state)->processor;
    audio::DynamicsSettings settings = processor.Settings();
    // Input Gain은 처리기 범위 ±96 dB로 자른다(UE는 100 이하만).
    const float gain = context.FloatIn(1);
    settings.inputGainDb =
        gain < -audio::MaxDynamicsGainDb
            ? -audio::MaxDynamicsGainDb
            : (gain > audio::MaxDynamicsGainDb ? audio::MaxDynamicsGainDb : gain);
    settings.thresholdDb = context.FloatIn(2);
    settings.releaseMs = ClampDynamicsMs(context.TimeIn(3), NumericLimits<float>::Max());
    settings.kneeBandwidthDb = context.IntIn(4) == static_cast<int32>(LimiterKnee::Soft)
                                   ? LimiterSoftKneeDb
                                   : LimiterHardKneeDb;
    ApplyDynamicsSettings(processor, settings);
    float* out = context.AudioOut(0);
    platform::MemoryCopy(out, context.AudioIn(0),
                         static_cast<usize>(context.frames) * sizeof(float));
    audio::PlanarView view;
    view.channelCount = 1;
    view.frameCount = context.frames;
    view.channels[0] = out;
    processor.Process(view);
}

// 처리기는 새 노드 것이고 이력만 옮긴다(3.60b절).
void CarryCompressor(SoundNodeCarry& carry) noexcept {
    audio::DynamicsProcessor* processor = carry.To<CompressorState>().processor;
    carry.CopyState();
    carry.To<CompressorState>().processor = processor;
    if (processor != nullptr && carry.From<CompressorState>().processor != nullptr) {
        processor->CopyStateFrom(*carry.From<CompressorState>().processor);
    }
}

void CarryLimiter(SoundNodeCarry& carry) noexcept {
    audio::DynamicsProcessor* processor = carry.To<LimiterState>().processor;
    if (processor != nullptr && carry.From<LimiterState>().processor != nullptr) {
        processor->CopyStateFrom(*carry.From<LimiterState>().processor);
    }
}

} // namespace

const SoundNodeType CompressorNode{"Sound.Compressor",
                                   1,
                                   &DescribeCompressor,
                                   &CompressorStateBytes,
                                   &InitCompressor,
                                   &ExecuteCompressor,
                                   &CarryCompressor,
                                   nullptr,
                                   nullptr,
                                   &DynamicsNodeResourceBytes,
                                   &CreateCompressorResource,
                                   &DestroyDynamicsNodeResource};

const SoundNodeType LimiterNode{"Sound.Limiter",
                                1,
                                &DescribeLimiter,
                                &LimiterStateBytes,
                                &InitLimiter,
                                &ExecuteLimiter,
                                &CarryLimiter,
                                nullptr,
                                nullptr,
                                &DynamicsNodeResourceBytes,
                                &CreateLimiterResource,
                                &DestroyDynamicsNodeResource};

} // namespace rocks::soundgraph::nodes
