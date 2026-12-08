#include "SoundNodeList.h"

#include <Audio/WaveTableSampler.h>
#include <AudioAssets/SoundSourceRef.h>
#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <Platform/PlatformMath.h>
#include <SoundGraph/SoundGraphServices.h>

// WaveTable 노드다(Docs/Design/AudioSystem 3.57.47절 f10e — UE 5.8 MetaSound WaveTable 노드,
// 결함 고침). f10e1: Evaluate WaveTable·Evaluate WaveTableBank·Get WaveTable From Bank(블록 값·표).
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

audio::WaveTableInterpolation InterpolationIn(const SoundNodeContext& context,
                                              uint32 pin) noexcept {
    int32 mode = context.IntIn(pin);
    mode = mode < 0 ? 0 : (mode > LastWaveTableInterpolation ? LastWaveTableInterpolation : mode);
    return static_cast<audio::WaveTableInterpolation>(mode);
}

// 유한하지 않은 입력은 0으로 읽는다(표 값은 늘 유한하다 — 3.57.47절 f10e1).
float FiniteOrZero(float value) noexcept {
    return platform::PlatformMath::IsFinite(value) ? value : 0.0f;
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

// 표의 phase 위치 단일 표본(Hold)이다(UE 노드는 블록마다 Reset한 sampler — 상태 없음).
float EvaluateHold(const audio::WaveTableView& table, float phase,
                   audio::WaveTableInterpolation interpolation) noexcept {
    audio::WaveTableSampler sampler;
    sampler.settings.phase = phase;
    sampler.settings.interpolation = interpolation;
    return sampler.ProcessSingle(table, audio::WaveTableSingleSampleMode::Hold);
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
    const float input = ClampTo(FiniteOrZero(context.FloatIn(EvaluateInputPin)), 0.0f, 1.0f);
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
    const float input = ClampTo(FiniteOrZero(context.FloatIn(BankEvaluateInputPin)), minimum, 1.0f);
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

} // namespace

const SoundNodeType WaveTableEvaluateNode{"Sound.WaveTableEvaluate",  1,
                                          &DescribeWaveTableEvaluate, &NoWaveTableState,
                                          &InitNoWaveTableState,      &ExecuteWaveTableEvaluate};

const SoundNodeType WaveTableBankEvaluateNode{"Sound.WaveTableBankEvaluate",
                                              1,
                                              &DescribeWaveTableBankEvaluate,
                                              &BankEvaluateStateBytes,
                                              &InitBankEvaluate,
                                              &ExecuteWaveTableBankEvaluate};

const SoundNodeType WaveTableGetNode{"Sound.WaveTableGet",
                                     1,
                                     &DescribeWaveTableGet,
                                     &WaveTableGetStateBytes,
                                     &InitWaveTableGet,
                                     &ExecuteWaveTableGet,
                                     nullptr,
                                     nullptr,
                                     &WaveTableGetResourceBytes,
                                     &CreateWaveTableGetResource,
                                     &DestroyWaveTableGetResource};

} // namespace rocks::soundgraph::nodes
