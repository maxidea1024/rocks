#include "SoundNodeList.h"

#include <Audio/WaveTableSampler.h>
#include <AudioAssets/SoundSourceRef.h>
#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <Platform/PlatformMath.h>
#include <SoundGraph/SoundGraphServices.h>

// WaveTable 노드다(Docs/Design/AudioSystem 3.57.47절 f10e — UE 5.8 MetaSound WaveTable 노드,
// 결함 고침). f10e1: Evaluate WaveTable·Evaluate WaveTableBank·Get WaveTable From Bank(블록 값·표),
// f10e2: WaveTable Envelope, f10e3: WaveTable Oscillator·Player(오디오).
namespace rocks::soundgraph::nodes {

namespace {

// Interpolation Int 핀 범위·기본값이다(UE EnumWaveTableInterpolationMode — None·Linear·Cubic).
constexpr int32 LastWaveTableInterpolation =
    static_cast<int32>(audio::WaveTableInterpolationCount) - 1;
constexpr int32 DefaultWaveTableInterpolation =
    static_cast<int32>(audio::WaveTableInterpolation::Linear);

// Evaluate 입력 핀이다.
constexpr uint32 EvaluateTablePin = 0;
constexpr uint32 EvaluateInputPin = 1;
constexpr uint32 EvaluateInterpolationPin = 2;
// Bank Evaluate 입력 핀이다.
constexpr uint32 BankEvaluateBankPin = 0;
constexpr uint32 BankEvaluateInputPin = 1;
constexpr uint32 BankEvaluateIndexPin = 2;
constexpr uint32 BankEvaluateInterpolationPin = 3;
// Get 입력 핀이다.
constexpr uint32 GetBankPin = 0;
constexpr uint32 GetIndexPin = 1;
// Envelope 핀·Mode 범위·기본 Duration이다(UE EnumWaveTableEnvelopeMode — Zero·Unit·Hold·Loop).
constexpr uint32 EnvelopeTablePin = 0;
constexpr uint32 EnvelopePlayPin = 1;
constexpr uint32 EnvelopeStopPin = 2;
constexpr uint32 EnvelopePausePin = 3;
constexpr uint32 EnvelopeDurationPin = 4;
constexpr uint32 EnvelopeModePin = 5;
constexpr uint32 EnvelopeInterpolationPin = 6;
constexpr uint32 EnvelopeFinishedPin = 0;
constexpr uint32 EnvelopeOutPin = 1;
constexpr int32 LastWaveTableMode = static_cast<int32>(audio::WaveTableSingleSampleModeCount) - 1;
constexpr double DefaultEnvelopeSeconds = 1.0;
// 서 있는 envelope의 경과 표지, 블록에 trigger가 없는 frame 표지다.
constexpr double WaveTableEnvelopeIdle = -1.0;
constexpr int32 NoTriggerFrame = -1;
// Oscillator 핀·주파수 범위·기본값이다(UE [−20000, 20000] Hz, 440).
constexpr uint32 OscillatorPlayPin = 0;
constexpr uint32 OscillatorStopPin = 1;
constexpr uint32 OscillatorTablePin = 2;
constexpr uint32 OscillatorSyncPin = 3;
constexpr uint32 OscillatorFrequencyPin = 4;
constexpr uint32 OscillatorPhasePin = 5;
constexpr float MaxWaveTableFrequency = 20000.0f;
constexpr float DefaultWaveTableFrequency = 440.0f;
// Player 핀·Pitch Shift 범위(UE MaxAbsPitchShiftInSemitones)·옥타브 반음 수다.
constexpr uint32 WaveTablePlayerPlayPin = 0;
constexpr uint32 WaveTablePlayerStopPin = 1;
constexpr uint32 WaveTablePlayerSyncPin = 2;
constexpr uint32 WaveTablePlayerBankPin = 3;
constexpr uint32 WaveTablePlayerIndexPin = 4;
constexpr uint32 WaveTablePlayerPitchPin = 5;
constexpr uint32 WaveTablePlayerLoopPin = 6;
constexpr uint32 WaveTablePlayerPhasePin = 7;
constexpr uint32 WaveTablePlayerOutPin = 0;
constexpr uint32 WaveTablePlayerFinishedPin = 1;
constexpr float MaxWaveTablePitchShift = 72.0f;
constexpr double WaveTableSemitonesPerOctave = 12.0;

audio::WaveTableInterpolation InterpolationIn(const SoundNodeContext& context,
                                              uint32 pin) noexcept {
    int32 mode = context.IntIn(pin);
    mode = mode < 0 ? 0 : (mode > LastWaveTableInterpolation ? LastWaveTableInterpolation : mode);
    return static_cast<audio::WaveTableInterpolation>(mode);
}

// 색인 입력(Index·TableIndex)의 유한하지 않은 값은 0으로 읽는다(3.57.47절 f10e1 — UE는 정의되지
// 않은 int 변환).
float FiniteOrZero(float value) noexcept {
    return platform::PlatformMath::IsFinite(value) ? value : 0.0f;
}

// 자르는 입력(Input)의 NaN은 0으로 읽는다(±inf는 자르기에 맡긴다 — UE Clamp와 같다).
float NanToZero(float value) noexcept {
    return platform::PlatformMath::IsNaN(value) ? 0.0f : value;
}

float ClampTo(float value, float minimum, float maximum) noexcept {
    return value < minimum ? minimum : (value > maximum ? maximum : value);
}

// |index|를 entry 수 count(> 0)로 감은 [0, count) 색인이다(UE WrapIndexSmooth).
double WrapEntryIndex(float index, uint32 count) noexcept {
    double value = platform::PlatformMath::Abs(static_cast<double>(FiniteOrZero(index)));
    const auto entries = static_cast<double>(count);
    value -= platform::PlatformMath::Floor(value / entries) * entries;
    return value < entries ? value : 0.0;
}

// 표의 phase 위치 단일 표본이다(UE 노드는 블록마다 Reset한 sampler — 상태 없음).
float EvaluateSingle(const audio::WaveTableView& table, float phase,
                     audio::WaveTableInterpolation interpolation,
                     audio::WaveTableSingleSampleMode mode) noexcept {
    audio::WaveTableSampler sampler;
    sampler.settings.phase = phase;
    sampler.settings.interpolation = interpolation;
    return sampler.ProcessSingle(table, mode);
}

float EvaluateHold(const audio::WaveTableView& table, float phase,
                   audio::WaveTableInterpolation interpolation) noexcept {
    return EvaluateSingle(table, phase, interpolation, audio::WaveTableSingleSampleMode::Hold);
}

usize NoWaveTableState(const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    return 0;
}

void InitNoWaveTableState(void*, const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
}

// --- Evaluate WaveTable ---

Result<void> DescribeWaveTableEvaluate(const SoundNodeSettings&, SoundNodeLayout& layout) noexcept {
    layout.AddInput("WaveTable", SoundPinType::WaveTable);
    layout.AddInput("Input", SoundPinType::Float, SoundValue::Float(0.0f));
    layout.AddInput("Interpolation", SoundPinType::Int,
                    SoundValue::Int(DefaultWaveTableInterpolation));
    layout.AddOutput("Output", SoundPinType::Float);
    return Result<void>::Success();
}

void ExecuteWaveTableEvaluate(void*, const SoundNodeContext& context) noexcept {
    const float input = ClampTo(NanToZero(context.FloatIn(EvaluateInputPin)), 0.0f, 1.0f);
    context.FloatOut(0) = EvaluateHold(context.WaveTableIn(EvaluateTablePin).View(), input,
                                       InterpolationIn(context, EvaluateInterpolationPin));
}

// --- Evaluate WaveTableBank ---

// 캐시다(UE FCachedState — 키에 bank 주소를 더한다, UE는 bank가 바뀌어도 앞 값을 낸다).
struct BankEvaluateState {
    const SoundGraphWaveTableBank* bank = nullptr;
    float index = 0.0f;
    float input = 0.0f;
    audio::WaveTableInterpolation interpolation = audio::WaveTableInterpolation::Linear;
    float value = 0.0f;
    bool cached = false;
};

Result<void> DescribeWaveTableBankEvaluate(const SoundNodeSettings&,
                                           SoundNodeLayout& layout) noexcept {
    layout.AddInput("WaveTableBank", SoundPinType::WaveTableBank);
    layout.AddInput("Input", SoundPinType::Float, SoundValue::Float(0.0f));
    layout.AddInput("Index", SoundPinType::Float, SoundValue::Float(0.0f));
    layout.AddInput("Interpolation", SoundPinType::Int,
                    SoundValue::Int(DefaultWaveTableInterpolation));
    layout.AddOutput("Output", SoundPinType::Float);
    return Result<void>::Success();
}

usize BankEvaluateStateBytes(const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    return sizeof(BankEvaluateState);
}

void InitBankEvaluate(void* state, const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    (void)ConstructAt<BankEvaluateState>(state);
}

void ExecuteWaveTableBankEvaluate(void* state, const SoundNodeContext& context) noexcept {
    BankEvaluateState& cache = *static_cast<BankEvaluateState*>(state);
    const SoundGraphWaveTableBank* bank = context.WaveTableBankIn(BankEvaluateBankPin);
    if (bank == nullptr || bank->Count() == 0) {
        cache = BankEvaluateState{};
        context.FloatOut(0) = 0.0f;
        return;
    }

    const float minimum = bank->bipolar ? -1.0f : 0.0f;
    const float input = ClampTo(NanToZero(context.FloatIn(BankEvaluateInputPin)), minimum, 1.0f);
    const float index = FiniteOrZero(context.FloatIn(BankEvaluateIndexPin));
    const audio::WaveTableInterpolation interpolation =
        InterpolationIn(context, BankEvaluateInterpolationPin);
    if (cache.cached && cache.bank == bank && cache.index == index && cache.input == input &&
        cache.interpolation == interpolation) {
        context.FloatOut(0) = cache.value;
        return;
    }

    // floor·(floor + 1) mod 수 entry를 소수부로 섞는다(UE Floor % Num·Ceil % Num).
    const uint32 count = bank->Count();
    const double wrapped = WrapEntryIndex(index, count);
    const auto floor = static_cast<uint32>(wrapped);
    const auto fraction = static_cast<float>(wrapped - static_cast<double>(floor));
    float value = EvaluateHold(bank->Table(floor), input, interpolation);
    const uint32 ceil = (floor + 1) % count;
    if (fraction > 0.0f && ceil != floor) {
        const float high = EvaluateHold(bank->Table(ceil), input, interpolation);
        value = value * (1.0f - fraction) + high * fraction;
    }

    cache.bank = bank;
    cache.index = index;
    cache.input = input;
    cache.interpolation = interpolation;
    cache.value = value;
    cache.cached = true;
    context.FloatOut(0) = value;
}

// --- Get WaveTable From Bank ---

// 섞은 표 버퍼다(노드 자원 — 생성 때 제어 쪽에서 잡는다, 3.57.47절 f10e1).
struct WaveTableGetResource {
    explicit WaveTableGetResource(Allocator& allocator) noexcept : samples(allocator) {
    }

    Array<float> samples;
};

struct WaveTableGetState {
    const SoundGraphWaveTableBank* bank = nullptr;
    double index = 0.0;
    bool cached = false;
    SoundWaveTableView out;
    float* buffer = nullptr;
    uint32 capacity = 0;
};

Result<void> DescribeWaveTableGet(const SoundNodeSettings&, SoundNodeLayout& layout) noexcept {
    layout.AddInput("WaveTableBank", SoundPinType::WaveTableBank);
    layout.AddInput("TableIndex", SoundPinType::Float, SoundValue::Float(0.0f));
    layout.AddOutput("Out", SoundPinType::WaveTable);
    return Result<void>::Success();
}

usize WaveTableGetStateBytes(const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    return sizeof(WaveTableGetState);
}

usize WaveTableGetResourceBytes(const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    return sizeof(WaveTableGetResource);
}

// 버퍼 표본 수 = max(4096, 스냅숏의 entry 둘 이상 FixedResolution bank 표본 수 최댓값)이다.
uint32 WaveTableGetCapacity(const SoundNodeEnvironment& environment) noexcept {
    uint32 samples = audio::WaveTableMaxPowerOfTwoSamples;
    const SoundGeneratorWaveTableBanks* banks = environment.waveTableBanks;
    if (banks == nullptr) {
        return samples;
    }

    for (uint32 slot = 0; slot < banks->count; ++slot) {
        const SoundGraphWaveTableBank* bank = banks->banks[slot].Get();
        if (bank == nullptr || bank->Count() < 2 ||
            bank->sampleMode != audio::WaveTableSampleMode::FixedResolution) {
            continue;
        }

        for (uint32 entry = 0; entry < bank->Count(); ++entry) {
            const uint32 count = bank->Table(entry).count;
            samples = count > samples ? count : samples;
        }
    }

    return samples;
}

Result<void> CreateWaveTableGetResource(void* resource, const SoundNodeSettings&,
                                        const SoundNodeEnvironment& environment,
                                        Allocator& allocator) noexcept {
    WaveTableGetResource& created = *ConstructAt<WaveTableGetResource>(resource, allocator);
    if (!created.samples.TryResize(WaveTableGetCapacity(environment))) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

void DestroyWaveTableGetResource(void* resource) noexcept {
    static_cast<WaveTableGetResource*>(resource)->~WaveTableGetResource();
}

void InitWaveTableGet(void* state, const SoundNodeSettings&,
                      const SoundNodeEnvironment& environment) noexcept {
    WaveTableGetState& get = *ConstructAt<WaveTableGetState>(state);
    if (environment.resource != nullptr) {
        Array<float>& samples = static_cast<WaveTableGetResource*>(environment.resource)->samples;
        get.buffer = samples.Data();
        get.capacity = static_cast<uint32>(samples.Size());
    }
}

// low·high를 g로 섞어 버퍼에 쓴 Float 표다(표본 수는 high — UE Last(), 짧은 low는 0으로 섞는다).
SoundWaveTableView BlendTables(const audio::WaveTableView& low, const audio::WaveTableView& high,
                               float gain, float* buffer) noexcept {
    for (uint32 sample = 0; sample < high.count; ++sample) {
        const float lowValue = sample < low.count ? low.Sample(sample) : 0.0f;
        buffer[sample] = lowValue * (1.0f - gain) + high.Sample(sample) * gain;
    }

    audio::WaveTableView blended;
    blended.data = buffer;
    blended.count = high.count;
    blended.bitDepth = audio::WaveTableBitDepth::Float;
    blended.finalValue = low.finalValue * (1.0f - gain) + high.finalValue * gain;
    return SoundWaveTableView::From(blended);
}

void ExecuteWaveTableGet(void* state, const SoundNodeContext& context) noexcept {
    WaveTableGetState& get = *static_cast<WaveTableGetState*>(state);
    const SoundGraphWaveTableBank* bank = context.WaveTableBankIn(GetBankPin);
    if (bank == nullptr || bank->Count() == 0) {
        get.bank = nullptr;
        get.cached = false;
        get.out = SoundWaveTableView{};
        context.WaveTableOut(0) = get.out;
        return;
    }

    const uint32 count = bank->Count();
    const double index = WrapEntryIndex(context.FloatIn(GetIndexPin), count);
    if (get.cached && get.bank == bank && get.index == index) {
        context.WaveTableOut(0) = get.out;
        return;
    }

    get.bank = bank;
    get.index = index;
    get.cached = true;
    const auto floor = static_cast<uint32>(index);
    const auto fraction = static_cast<float>(index - static_cast<double>(floor));
    const audio::WaveTableView low = bank->Table(floor);
    const uint32 ceil = (floor + 1) % count;
    // entry 하나·FixedSampleRate·소수부 0은 entry를 그대로 가리킨다(UE는 Float로 복사 — 같은 값).
    if (fraction <= 0.0f || ceil == floor ||
        bank->sampleMode != audio::WaveTableSampleMode::FixedResolution) {
        get.out = SoundWaveTableView::From(low);
    } else {
        const audio::WaveTableView high = bank->Table(ceil);
        if (high.count <= get.capacity) {
            get.out = BlendTables(low, high, fraction, get.buffer);
        } else {
            // 버퍼보다 큰 bank(게임 파라미터의 Maximum 해상도)는 섞지 않고 세어 엔진이 알린다.
            get.out = SoundWaveTableView::From(low);
            if (SoundGraphServices* services = context.environment->services; services != nullptr) {
                (void)platform::AtomicFetchAdd<platform::MemoryOrder::Relaxed>(
                    &services->waveTableUnblended, 1);
            }
        }
    }

    context.WaveTableOut(0) = get.out;
}

// --- WaveTable Envelope ---

// 블록마다 마지막 trigger frame이다(없으면 NoTriggerFrame).
int32 LastTriggerFrame(const TriggerBuffer& trigger) noexcept {
    return trigger.count != 0 ? static_cast<int32>(trigger.frames[trigger.count - 1])
                              : NoTriggerFrame;
}

audio::WaveTableSingleSampleMode EnvelopeModeIn(const SoundNodeContext& context) noexcept {
    int32 mode = context.IntIn(EnvelopeModePin);
    mode = mode < 0 ? 0 : (mode > LastWaveTableMode ? LastWaveTableMode : mode);
    return static_cast<audio::WaveTableSingleSampleMode>(mode);
}

// 서 있는 envelope 값이다(UE GetStopValue — Unit 1, Hold finalValue, 그 밖 0).
float EnvelopeStopValue(audio::WaveTableSingleSampleMode mode,
                        const audio::WaveTableView& table) noexcept {
    switch (mode) {
    case audio::WaveTableSingleSampleMode::Unit:
        return 1.0f;
    case audio::WaveTableSingleSampleMode::Hold:
        return table.finalValue;
    default:
        return 0.0f;
    }
}

// 넘친 시간 over(초)가 끝난 지점 frame이다(블록 끝에서 over만큼 앞 — UE는 거울상, 고침).
uint32 EnvelopeFinishFrame(double over, double rate, uint32 frames) noexcept {
    const double frame = static_cast<double>(frames) - platform::PlatformMath::Ceil(over * rate);
    const auto last = static_cast<double>(frames - 1);
    return frame <= 0.0 ? 0u : static_cast<uint32>(frame < last ? frame : last);
}

struct EnvelopeState {
    double elapsed = WaveTableEnvelopeIdle;
    bool paused = false;
    float held = 0.0f;
    float last = 0.0f;
};

Result<void> DescribeWaveTableEnvelope(const SoundNodeSettings&, SoundNodeLayout& layout) noexcept {
    layout.AddInput("WaveTable", SoundPinType::WaveTable);
    layout.AddInput("Play", SoundPinType::Trigger);
    layout.AddInput("Stop", SoundPinType::Trigger);
    layout.AddInput("Pause", SoundPinType::Trigger);
    layout.AddInput("Duration", SoundPinType::Time, SoundValue::Time(DefaultEnvelopeSeconds));
    layout.AddInput("Mode", SoundPinType::Int,
                    SoundValue::Int(static_cast<int32>(audio::WaveTableSingleSampleMode::Zero)));
    layout.AddInput("Interpolation", SoundPinType::Int,
                    SoundValue::Int(DefaultWaveTableInterpolation));
    layout.AddOutput("OnFinished", SoundPinType::Trigger);
    layout.AddOutput("Out", SoundPinType::Float);
    return Result<void>::Success();
}

usize EnvelopeStateBytes(const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    return sizeof(EnvelopeState);
}

void InitEnvelope(void* state, const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    (void)ConstructAt<EnvelopeState>(state);
}

void ExecuteWaveTableEnvelope(void* state, const SoundNodeContext& context) noexcept {
    EnvelopeState& envelope = *static_cast<EnvelopeState*>(state);
    TriggerBuffer& finished = context.TriggerOut(EnvelopeFinishedPin);
    finished.Clear();
    const auto rate = static_cast<double>(context.environment->mixRate);
    const double block = static_cast<double>(context.frames) / rate;
    double duration = context.TimeIn(EnvelopeDurationPin);
    duration = duration >= block ? duration : block;
    const audio::WaveTableSingleSampleMode mode = EnvelopeModeIn(context);
    const audio::WaveTableInterpolation interpolation =
        InterpolationIn(context, EnvelopeInterpolationPin);
    const audio::WaveTableView table = context.WaveTableIn(EnvelopeTablePin).View();
    const int32 play = LastTriggerFrame(context.TriggerIn(EnvelopePlayPin));
    const int32 stop = LastTriggerFrame(context.TriggerIn(EnvelopeStopPin));
    const int32 pause = LastTriggerFrame(context.TriggerIn(EnvelopePausePin));
    // 같은 frame이면 Stop이 이긴다(UE).
    if (play > stop) {
        envelope.elapsed = 0.0;
        envelope.paused = pause > play;
        envelope.held = EvaluateSingle(table, 0.0f, interpolation, mode);
    } else if (stop != NoTriggerFrame) {
        if (envelope.elapsed >= 0.0) {
            envelope.elapsed = WaveTableEnvelopeIdle;
            finished.Add(static_cast<uint32>(stop));
        }

        envelope.paused = false;
    } else if (pause != NoTriggerFrame && envelope.elapsed >= 0.0) {
        envelope.paused = !envelope.paused;
        envelope.held = envelope.last;
    }

    if (table.IsEmpty() && envelope.elapsed >= 0.0) {
        envelope.elapsed = WaveTableEnvelopeIdle;
        envelope.paused = false;
        finished.Add(0);
    }

    float value = 0.0f;
    if (envelope.elapsed < 0.0) {
        value = EnvelopeStopValue(mode, table);
    } else if (envelope.paused) {
        value = envelope.held;
    } else {
        const double phase = envelope.elapsed / duration;
        value = EvaluateSingle(table, static_cast<float>(phase < 1.0 ? phase : 1.0), interpolation,
                               mode);
        envelope.elapsed += block;
        // 끝 판정은 ≥다(UE >는 정수배 Duration에서 한 블록 늦다 — 고침).
        if (envelope.elapsed >= duration) {
            double over = envelope.elapsed - duration;
            if (mode == audio::WaveTableSingleSampleMode::Loop) {
                envelope.elapsed -=
                    platform::PlatformMath::Floor(envelope.elapsed / duration) * duration;
                over = envelope.elapsed;
            } else {
                envelope.elapsed = WaveTableEnvelopeIdle;
            }

            finished.Add(EnvelopeFinishFrame(over, rate, context.frames));
        }
    }

    envelope.last = value;
    context.FloatOut(EnvelopeOutPin) = value;
}

// --- WaveTable Oscillator·Player 공통 ---

// Sync trigger frame을 1로 둔 sync 배열이다(trigger가 없으면 빈 배열 — sampler 계약).
Span<const float> SyncSpan(const TriggerBuffer& sync, float* buffer, uint32 frames) noexcept {
    if (!sync.IsTriggered()) {
        return Span<const float>();
    }

    for (uint32 frame = 0; frame < frames; ++frame) {
        buffer[frame] = 0.0f;
    }

    for (uint32 index = 0; index < sync.count; ++index) {
        buffer[sync.frames[index]] = 1.0f;
    }

    return Span<const float>(buffer, frames);
}

void SilenceFrom(float* out, uint32 from, uint32 frames) noexcept {
    for (uint32 frame = from; frame < frames; ++frame) {
        out[frame] = 0.0f;
    }
}

// --- WaveTable Oscillator ---

struct WaveTableOscillatorState {
    audio::WaveTableSampler sampler;
    bool playing = false;
    float sync[SoundGraphBlockFrames] = {};
};

Result<void> DescribeWaveTableOscillator(const SoundNodeSettings&,
                                         SoundNodeLayout& layout) noexcept {
    layout.AddInput("Play", SoundPinType::Trigger);
    layout.AddInput("Stop", SoundPinType::Trigger);
    layout.AddInput("WaveTable", SoundPinType::WaveTable);
    layout.AddInput("Sync", SoundPinType::Trigger);
    layout.AddInput("Freq", SoundPinType::Float, SoundValue::Float(DefaultWaveTableFrequency));
    layout.AddInput("Phase Modulator", SoundPinType::Audio);
    layout.AddOutput("Out", SoundPinType::Audio);
    return Result<void>::Success();
}

usize WaveTableOscillatorStateBytes(const SoundNodeSettings&,
                                    const SoundNodeEnvironment&) noexcept {
    return sizeof(WaveTableOscillatorState);
}

void InitWaveTableOscillator(void* state, const SoundNodeSettings&,
                             const SoundNodeEnvironment&) noexcept {
    (void)ConstructAt<WaveTableOscillatorState>(state);
}

void ExecuteWaveTableOscillator(void* state, const SoundNodeContext& context) noexcept {
    WaveTableOscillatorState& oscillator = *static_cast<WaveTableOscillatorState*>(state);
    float* out = context.AudioOut(0);
    const int32 play = LastTriggerFrame(context.TriggerIn(OscillatorPlayPin));
    const int32 stop = LastTriggerFrame(context.TriggerIn(OscillatorStopPin));
    if (play != NoTriggerFrame || stop != NoTriggerFrame) {
        oscillator.playing = play > stop;
    }

    if (!oscillator.playing) {
        SilenceFrom(out, 0, context.frames);
        return;
    }

    // NaN Freq 블록은 무음이고 위상을 둔다(UE는 Clamp가 +20000 Hz — sampler에 넘기면 색인을
    // 지운다).
    const float requested = context.FloatIn(OscillatorFrequencyPin);
    if (platform::PlatformMath::IsNaN(requested)) {
        SilenceFrom(out, 0, context.frames);
        return;
    }

    // 블록마다 도는 표 주기 수다(UE Freq·BlockPeriod — 거꾸로 읽기 허용, 자르기로 감기 폭주 막음).
    const float frequency = ClampTo(requested, -MaxWaveTableFrequency, MaxWaveTableFrequency);
    oscillator.sampler.settings.freq =
        static_cast<float>(static_cast<double>(frequency) * static_cast<double>(context.frames) /
                           static_cast<double>(context.environment->mixRate));
    (void)oscillator.sampler.Process(
        context.WaveTableIn(OscillatorTablePin).View(),
        Span<const float>(context.AudioIn(OscillatorPhasePin), context.frames),
        SyncSpan(context.TriggerIn(OscillatorSyncPin), oscillator.sync, context.frames),
        Span<float>(out, context.frames));
}

// --- WaveTable Player ---

struct WaveTablePlayerState {
    audio::WaveTableSampler sampler;
    bool playing = false;
    float sync[SoundGraphBlockFrames] = {};
};

Result<void> DescribeWaveTablePlayer(const SoundNodeSettings&, SoundNodeLayout& layout) noexcept {
    layout.AddInput("Play", SoundPinType::Trigger);
    layout.AddInput("Stop", SoundPinType::Trigger);
    layout.AddInput("Sync", SoundPinType::Trigger);
    layout.AddInput("Bank", SoundPinType::WaveTableBank);
    layout.AddInput("Index", SoundPinType::Int, SoundValue::Int(0));
    layout.AddInput("Pitch Shift", SoundPinType::Float, SoundValue::Float(0.0f));
    layout.AddInput("Loop", SoundPinType::Bool, SoundValue::Bool(false));
    layout.AddInput("Phase Modulator", SoundPinType::Audio);
    layout.AddOutput("Mono Out", SoundPinType::Audio);
    layout.AddOutput("On Finished", SoundPinType::Trigger);
    return Result<void>::Success();
}

usize WaveTablePlayerStateBytes(const SoundNodeSettings&, const SoundNodeEnvironment&) noexcept {
    return sizeof(WaveTablePlayerState);
}

void InitWaveTablePlayer(void* state, const SoundNodeSettings&,
                         const SoundNodeEnvironment&) noexcept {
    (void)ConstructAt<WaveTablePlayerState>(state);
}

// bank entry를 한 블록 읽는다(one-shot이 이 블록에서 끝난 frame, 아니면 −1 — 3.57.47절 f10e3).
int32 RenderPlayerEntry(WaveTablePlayerState& player, const SoundNodeContext& context,
                        const SoundGraphWaveTableBank& bank, float* out) noexcept {
    const auto rate = static_cast<double>(context.environment->mixRate);
    const int64 index = context.IntIn(WaveTablePlayerIndexPin);
    const auto entry =
        static_cast<uint32>((index < 0 ? -index : index) % static_cast<int64>(bank.Count()));
    const audio::WaveTableView table = bank.Table(entry);
    player.sampler.settings.oneShot = !context.BoolIn(WaveTablePlayerLoopPin);
    if (table.count == 0) {
        // 빈 entry는 무음이고 one-shot이면 frame 0에 끝난다(Envelope 빈 표와 같다 — UE는 freq가
        // inf라 끝나지 않는다).
        SilenceFrom(out, 0, context.frames);
        return player.sampler.settings.oneShot ? 0 : NoTriggerFrame;
    }

    const float pitch = ClampTo(NanToZero(context.FloatIn(WaveTablePlayerPitchPin)),
                                -MaxWaveTablePitchShift, MaxWaveTablePitchShift);
    double ratio =
        platform::PlatformMath::Pow(2.0, static_cast<double>(pitch) / WaveTableSemitonesPerOctave);
    if (bank.sampleMode == audio::WaveTableSampleMode::FixedSampleRate) {
        ratio *= static_cast<double>(bank.sampleRate) / rate;
    }

    player.sampler.settings.freq = static_cast<float>(ratio * static_cast<double>(context.frames) /
                                                      static_cast<double>(table.count));
    return player.sampler.Process(
        table, Span<const float>(context.AudioIn(WaveTablePlayerPhasePin), context.frames),
        SyncSpan(context.TriggerIn(WaveTablePlayerSyncPin), player.sync, context.frames),
        Span<float>(out, context.frames));
}

void ExecuteWaveTablePlayer(void* state, const SoundNodeContext& context) noexcept {
    WaveTablePlayerState& player = *static_cast<WaveTablePlayerState*>(state);
    float* out = context.AudioOut(WaveTablePlayerOutPin);
    TriggerBuffer& finished = context.TriggerOut(WaveTablePlayerFinishedPin);
    finished.Clear();
    const int32 play = LastTriggerFrame(context.TriggerIn(WaveTablePlayerPlayPin));
    const int32 stop = LastTriggerFrame(context.TriggerIn(WaveTablePlayerStopPin));
    bool stopping = false;
    if (play > stop) {
        // Play는 처음부터 다시 읽는다(UE는 Reset하지 않아 끝난 one-shot을 다시 재생하지 못한다).
        player.playing = true;
        player.sampler.Reset();
    } else if (stop != NoTriggerFrame) {
        stopping = player.playing;
        player.playing = false;
    }

    if (!player.playing && !stopping) {
        SilenceFrom(out, 0, context.frames);
        return;
    }

    const SoundGraphWaveTableBank* bank = context.WaveTableBankIn(WaveTablePlayerBankPin);
    int32 ended = NoTriggerFrame;
    if (bank != nullptr && bank->Count() != 0) {
        ended = RenderPlayerEntry(player, context, *bank, out);
    } else {
        SilenceFrom(out, 0, context.frames);
    }

    if (stopping) {
        // Stop frame부터 지운다(frame 0 포함 — UE는 0이면 지우지 않는다).
        SilenceFrom(out, static_cast<uint32>(stop), context.frames);
        finished.Add(ended != NoTriggerFrame && ended < stop ? static_cast<uint32>(ended)
                                                             : static_cast<uint32>(stop));
    } else if (ended != NoTriggerFrame) {
        player.playing = false;
        finished.Add(static_cast<uint32>(ended));
    }
}

// 캐시는 bank 주소가 키라 버린다(다음 블록에 같은 값을 다시 계산한다 — 3.60b절).
void CarryBankEvaluate(SoundNodeCarry& carry) noexcept {
    carry.To<BankEvaluateState>() = BankEvaluateState{};
}

void CarryWaveTableGet(SoundNodeCarry& carry) noexcept {
    WaveTableGetState& to = carry.To<WaveTableGetState>();
    float* buffer = to.buffer;
    const uint32 capacity = to.capacity;
    to = WaveTableGetState{};
    to.buffer = buffer;
    to.capacity = capacity;
}

} // namespace

const SoundNodeType WaveTableEvaluateNode{"Sound.WaveTableEvaluate",  1,
                                          &DescribeWaveTableEvaluate, &NoWaveTableState,
                                          &InitNoWaveTableState,      &ExecuteWaveTableEvaluate,
                                          &CopySoundNodeState};

const SoundNodeType WaveTableBankEvaluateNode{"Sound.WaveTableBankEvaluate",
                                              1,
                                              &DescribeWaveTableBankEvaluate,
                                              &BankEvaluateStateBytes,
                                              &InitBankEvaluate,
                                              &ExecuteWaveTableBankEvaluate,
                                              &CarryBankEvaluate};

const SoundNodeType WaveTableGetNode{"Sound.WaveTableGet",
                                     1,
                                     &DescribeWaveTableGet,
                                     &WaveTableGetStateBytes,
                                     &InitWaveTableGet,
                                     &ExecuteWaveTableGet,
                                     &CarryWaveTableGet,
                                     nullptr,
                                     nullptr,
                                     &WaveTableGetResourceBytes,
                                     &CreateWaveTableGetResource,
                                     &DestroyWaveTableGetResource};

const SoundNodeType WaveTableEnvelopeNode{"Sound.WaveTableEnvelope",
                                          1,
                                          &DescribeWaveTableEnvelope,
                                          &EnvelopeStateBytes,
                                          &InitEnvelope,
                                          &ExecuteWaveTableEnvelope,
                                          &CopySoundNodeState};

const SoundNodeType WaveTableOscillatorNode{
    "Sound.WaveTableOscillator",  1,
    &DescribeWaveTableOscillator, &WaveTableOscillatorStateBytes,
    &InitWaveTableOscillator,     &ExecuteWaveTableOscillator,
    &CopySoundNodeState};

const SoundNodeType WaveTablePlayerNode{"Sound.WaveTablePlayer",  1,
                                        &DescribeWaveTablePlayer, &WaveTablePlayerStateBytes,
                                        &InitWaveTablePlayer,     &ExecuteWaveTablePlayer,
                                        &CopySoundNodeState};

} // namespace rocks::soundgraph::nodes
