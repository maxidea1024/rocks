#include <Base/NumericLimits.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Plume/PlumePortRuntime.h>
#include <PlumeTestFixtures/PlumeCompilerTestEnv.h>
#include <PlumeTestFixtures/PlumeFixtureClashPort.h>
#include <PlumeTestFixtures/PlumeFixtureLatePort.h>
#include <PlumeTestFixtures/PlumeFixtureLossyPort.h>
#include <PlumeTestFixtures/PlumeFixtureOtherPort.h>
#include <PlumeTestFixtures/PlumeFixturePort.h>
#include <PlumeTestFixtures/PlumeFixturePorts.h>
#include <PlumeTestFixtures/PlumeFixtureTickHook.h>
#include <PlumeTestFixtures/PlumeFixtureTickPort.h>

// 시험 포트 실행 객체다(Docs/Design/Plume/09-DataPorts/09.10-Pu8dPortRuntime.ko.md 9.10.9절 —
// 함수별 값은 PlumeFixturePorts.h 서술 주석).
namespace rocks {

namespace plume_fixture_runtimes {

namespace {

constexpr uint32 TaggedComponents = 3;
constexpr float TaggedSecond = 2.0f;
constexpr float TaggedThird = 3.0f;

// Tick 데이터의 초기화 표지다(0으로 채운 데이터를 InitInstance가 덮었는지 본다).
constexpr uint32 TickInitMagic = 0x504c5449u;

// Tick 데이터를 PlumeFixtureTickDataSize로 채우는 여분 칸 수다.
constexpr usize TickReservedWords = 5;

// 시험이 건 앞 tick hook이다(PlumeFixtureTickHook.h — 시험 스레드에서만 바꾼다).
PlumeFixtureTickHook tickHook = nullptr;

using RuntimeResult = Result<UniquePtr<PlumePortRuntime>>;
using BindResult = Result<PlumeVmBoundExternal>;

BindResult Bound(PlumeVmExternalFunction function, const void* userData) noexcept {
    return BindResult::Success(PlumeVmBoundExternal{function, const_cast<void*>(userData)});
}

BindResult NotFound() noexcept {
    return BindResult::Failure(ErrorCode::NotFound);
}

bool Shape(const PlumePortBindInfo& info, uint32 version, uint32 inputs, uint32 outputs) noexcept {
    return info.functionVersion == version && info.inputCount == inputs &&
           info.outputCount == outputs;
}

template <typename T, typename... Args>
RuntimeResult Make(Args&&... args) noexcept {
    auto made = UniquePtr<T>::TryMake(plume_compiler_test::TestAllocator(), Forward<Args>(args)...);
    if (!made) {
        return RuntimeResult::Failure(made.Error());
    }

    return RuntimeResult::Success(Move(made.Value()));
}

const float& FloatOf(const PlumeVmExternalContext& context) noexcept {
    return *static_cast<const float*>(context.UserData());
}

// 출력 0 = 입력 0 × (userData의 float).
ErrorCode ScaleRows(const PlumeVmExternalContext& context) noexcept {
    const float scale = FloatOf(context);
    for (int32 row = 0; row < context.RowCount(); ++row) {
        context.SetOutputFloat(0, row, context.InputFloat(0, row) * scale);
    }

    return ErrorCode::None;
}

// 출력 0 = 입력 0.
ErrorCode EchoRows(const PlumeVmExternalContext& context) noexcept {
    for (int32 row = 0; row < context.RowCount(); ++row) {
        context.SetOutputFloat(0, row, context.InputFloat(0, row));
    }

    return ErrorCode::None;
}

// 출력 0 = userData의 float.
ErrorCode ConstantRows(const PlumeVmExternalContext& context) noexcept {
    const float value = FloatOf(context);
    for (int32 row = 0; row < context.RowCount(); ++row) {
        context.SetOutputFloat(0, row, value);
    }

    return ErrorCode::None;
}

// 출력 (s, 2s, 3s), s = userData의 float.
ErrorCode TaggedRows(const PlumeVmExternalContext& context) noexcept {
    const float scale = FloatOf(context);
    for (int32 row = 0; row < context.RowCount(); ++row) {
        context.SetOutputFloat(0, row, scale);
        context.SetOutputFloat(1, row, scale * TaggedSecond);
        context.SetOutputFloat(2, row, scale * TaggedThird);
    }

    return ErrorCode::None;
}

// 출력 0 = 그 행 난수 카운터(Counter — UsesRandomCounter).
ErrorCode CounterRows(const PlumeVmExternalContext& context) noexcept {
    for (int32 row = 0; row < context.RowCount(); ++row) {
        context.SetOutputFloat(0, row, static_cast<float>(context.NextRandomCounter(row)));
    }

    return ErrorCode::None;
}

// 출력 없음(Emit — 실행 핀 함수의 결합만 시험한다).
ErrorCode NoRows(const PlumeVmExternalContext& context) noexcept {
    (void)context;
    return ErrorCode::None;
}

// 가변 성분 수 표다(userData로 수를 넘긴다 — 값은 0..PlumeFixtureMaxVariadicComponents).
constexpr uint32 VariadicCounts[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
static_assert(sizeof(VariadicCounts) / sizeof(VariadicCounts[0]) ==
              PlumeFixtureMaxVariadicComponents + 1);

uint32 CountOf(const PlumeVmExternalContext& context) noexcept {
    return *static_cast<const uint32*>(context.UserData());
}

// 가변 핀 목록의 성분 수다(float 1, vec3 3 — Gather·Spread가 받는 타입). 모르는 타입이면 거짓.
bool VariadicComponents(Span<const PlumeCompiledVariadicPin> pins, uint32& out) noexcept {
    out = 0;
    for (const PlumeCompiledVariadicPin& pin : pins) {
        if (pin.type.View() == "float") {
            out += 1;
        } else if (pin.type.View() == "vec3") {
            out += 3;
        } else {
            return false;
        }
    }

    return out <= PlumeFixtureMaxVariadicComponents;
}

// 출력 0 = 입력 0 × (입력 1.. 합), 가변 성분 수는 userData(Gather).
ErrorCode GatherRows(const PlumeVmExternalContext& context) noexcept {
    const uint32 count = CountOf(context);
    for (int32 row = 0; row < context.RowCount(); ++row) {
        float sum = 0.0f;
        for (uint32 input = 0; input < count; ++input) {
            sum += context.InputFloat(1 + input, row);
        }

        context.SetOutputFloat(0, row, context.InputFloat(0, row) * sum);
    }

    return ErrorCode::None;
}

// 출력 0 = 가변 성분 수, 출력 1.. = 입력 0(Spread).
ErrorCode SpreadRows(const PlumeVmExternalContext& context) noexcept {
    const uint32 count = CountOf(context);
    for (int32 row = 0; row < context.RowCount(); ++row) {
        context.SetOutputFloat(0, row, static_cast<float>(count));
        for (uint32 output = 0; output < count; ++output) {
            context.SetOutputFloat(1 + output, row, context.InputFloat(0, row));
        }
    }

    return ErrorCode::None;
}

bool LinearMode(Span<const PlumeCompiledSpecifierData> specifiers) noexcept {
    return specifiers.Size() == 1 && specifiers[0].key.View() == "Mode" &&
           specifiers[0].value.View() == "Linear";
}

// PlumeFixturePort 실행 객체: 인스턴스 데이터 없음, 모든 결합이 scale_을 공유한다.
class FixtureRuntime final : public PlumePortRuntime {
public:
    explicit FixtureRuntime(float scale) noexcept : scale_(scale) {
    }

    BindResult Bind(const PlumePortBindInfo& info, void* data) const noexcept override {
        (void)data;
        if (info.function == "Scale" && Shape(info, PlumeFixtureScaleVersion, 1, 1)) {
            return Bound(&ScaleRows, &scale_);
        }

        if ((info.function == "Echo" && Shape(info, PlumeFixtureEchoVersion, 1, 1)) ||
            (info.function == "CaseEcho" && Shape(info, 0, 1, 1))) {
            return Bound(&EchoRows, nullptr);
        }

        if (info.function == "Tagged" && Shape(info, 0, 0, TaggedComponents) &&
            LinearMode(info.specifiers)) {
            return Bound(&TaggedRows, &scale_);
        }

        if ((info.function == "SystemOnly" || info.function == "EmitterOnly" ||
             info.function == "EventOnly") &&
            Shape(info, 0, 0, 1)) {
            return Bound(&ConstantRows, &scale_);
        }

        if (info.function == "Emit" && Shape(info, 0, 1, 0)) {
            return Bound(&NoRows, nullptr);
        }

        if (info.function == "Counter" && Shape(info, 0, 0, 1)) {
            return Bound(&CounterRows, nullptr);
        }

        uint32 components = 0;
        if (info.function == "Gather" && info.variadicOutputs.IsEmpty() &&
            VariadicComponents(info.variadicInputs, components) &&
            Shape(info, 0, 1 + components, 1)) {
            return Bound(&GatherRows, &VariadicCounts[components]);
        }

        if (info.function == "Spread" && info.variadicInputs.IsEmpty() &&
            VariadicComponents(info.variadicOutputs, components) &&
            Shape(info, 0, 1, 1 + components)) {
            return Bound(&SpreadRows, &VariadicCounts[components]);
        }

        return NotFound();
    }

private:
    float scale_;
};

// PlumeFixtureOtherPort 실행 객체: Value = PlumeFixtureOtherValue.
class OtherRuntime final : public PlumePortRuntime {
public:
    BindResult Bind(const PlumePortBindInfo& info, void* data) const noexcept override {
        (void)data;
        if (info.function == "Value" && Shape(info, PlumeFixtureOtherValueVersion, 0, 1)) {
            return Bound(&ConstantRows, &value_);
        }

        return NotFound();
    }

private:
    float value_ = PlumeFixtureOtherValue;
};

// 결합할 함수가 없는 실행 객체(Clash·Late·Lossy).
class EmptyRuntime final : public PlumePortRuntime {
public:
    BindResult Bind(const PlumePortBindInfo& info, void* data) const noexcept override {
        (void)info;
        (void)data;
        return NotFound();
    }
};

// Tick 인스턴스 데이터다(PlumeFixtureTickDataSize byte).
struct TickData {
    uint32 magic;
    uint32 initNumber;
    uint32 preTicks;
    uint32 postTicks;
    float scale;
    uint32 reserved[TickReservedWords];
};

static_assert(sizeof(TickData) == PlumeFixtureTickDataSize, "Tick data size must match its desc");

TickData& TickOf(void* data) noexcept {
    return *static_cast<TickData*>(data);
}

const TickData& TickOf(const PlumeVmExternalContext& context) noexcept {
    return *static_cast<const TickData*>(context.UserData());
}

ErrorCode TickScaleRows(const PlumeVmExternalContext& context) noexcept {
    const float scale = TickOf(context).scale;
    for (int32 row = 0; row < context.RowCount(); ++row) {
        context.SetOutputFloat(0, row, context.InputFloat(0, row) * scale);
    }

    return ErrorCode::None;
}

ErrorCode TickInitCountRows(const PlumeVmExternalContext& context) noexcept {
    const auto value = static_cast<float>(TickOf(context).initNumber);
    for (int32 row = 0; row < context.RowCount(); ++row) {
        context.SetOutputFloat(0, row, value);
    }

    return ErrorCode::None;
}

ErrorCode TickPreTicksRows(const PlumeVmExternalContext& context) noexcept {
    const auto value = static_cast<float>(TickOf(context).preTicks);
    for (int32 row = 0; row < context.RowCount(); ++row) {
        context.SetOutputFloat(0, row, value);
    }

    return ErrorCode::None;
}

struct TickSettings {
    float scale;
    bool failInit;
    int32 reinitEvery;
    int32 tickFirst;
    int32 tickLast;
};

// PlumeFixtureTickPort 실행 객체(동작은 PlumeFixtureTickPort.h).
class TickRuntime final : public PlumePortRuntime {
public:
    explicit TickRuntime(const TickSettings& settings) noexcept : settings_(settings) {
    }

    Result<void> InitInstance(void* data,
                              const PlumePortInstanceContext& context) const noexcept override {
        (void)context;
        if (settings_.failInit) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        TickData& tick = TickOf(data);
        if (tick.magic != 0) {
            // 묶음은 0으로 채운 데이터를 준다(9.10.4절) — 아니면 시험이 잡도록 초기화를 거절한다.
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        // 묶음 소유 스레드에서만 부르므로 셈에 동기화가 필요 없다.
        ++inits_;
        tick.magic = TickInitMagic;
        tick.initNumber = inits_;
        tick.scale = settings_.scale;
        return Result<void>::Success();
    }

    void DestroyInstance(void* data,
                         const PlumePortInstanceContext& context) const noexcept override {
        (void)context;
        TickOf(data).magic = 0;
    }

    bool TickInstance(void* data, const PlumePortInstanceContext& context,
                      float deltaSeconds) const noexcept override {
        (void)deltaSeconds;
        TickData& tick = TickOf(data);
        ++tick.preTicks;
        if (tickHook != nullptr) {
            tickHook(context);
        }

        return settings_.reinitEvery > 0 &&
               tick.preTicks % static_cast<uint32>(settings_.reinitEvery) == 0;
    }

    bool TickInstancePostSimulate(void* data, const PlumePortInstanceContext& context,
                                  float deltaSeconds) const noexcept override {
        (void)context;
        (void)deltaSeconds;
        ++TickOf(data).postTicks;
        return false;
    }

    BindResult Bind(const PlumePortBindInfo& info, void* data) const noexcept override {
        if (data == nullptr || TickOf(data).magic != TickInitMagic) {
            return BindResult::Failure(ErrorCode::InvalidArgument);
        }

        if (info.function == "Scale" && Shape(info, 0, 1, 1)) {
            return Bound(&TickScaleRows, data);
        }

        if (info.function == "InitCount" && Shape(info, 0, 0, 1)) {
            return Bound(&TickInitCountRows, data);
        }

        if (info.function == "PreTicks" && Shape(info, 0, 0, 1)) {
            return Bound(&TickPreTicksRows, data);
        }

        return NotFound();
    }

    PlumePortTickGroups TickGroups(const void* data) const noexcept override {
        (void)data;
        return PlumePortTickGroups{.first = static_cast<uint32>(settings_.tickFirst),
                                   .last = settings_.tickLast < 0
                                               ? NumericLimits<uint32>::Max()
                                               : static_cast<uint32>(settings_.tickLast)};
    }

private:
    TickSettings settings_;
    mutable uint32 inits_ = 0;
};

} // namespace

} // namespace plume_fixture_runtimes

void SetPlumeFixtureTickHook(PlumeFixtureTickHook hook) noexcept {
    plume_fixture_runtimes::tickHook = hook;
}

Result<UniquePtr<PlumePortRuntime>>
PlumeFixturePort::MakeRuntime(const PlumePortRuntimeSource& source) const noexcept {
    (void)source;
    return plume_fixture_runtimes::Make<plume_fixture_runtimes::FixtureRuntime>(scale);
}

Result<UniquePtr<PlumePortRuntime>>
PlumeFixtureOtherPort::MakeRuntime(const PlumePortRuntimeSource& source) const noexcept {
    (void)source;
    return plume_fixture_runtimes::Make<plume_fixture_runtimes::OtherRuntime>();
}

Result<UniquePtr<PlumePortRuntime>>
PlumeFixtureClashPort::MakeRuntime(const PlumePortRuntimeSource& source) const noexcept {
    (void)source;
    return plume_fixture_runtimes::Make<plume_fixture_runtimes::EmptyRuntime>();
}

Result<UniquePtr<PlumePortRuntime>>
PlumeFixtureLatePort::MakeRuntime(const PlumePortRuntimeSource& source) const noexcept {
    (void)source;
    return plume_fixture_runtimes::Make<plume_fixture_runtimes::EmptyRuntime>();
}

Result<UniquePtr<PlumePortRuntime>>
PlumeFixtureLossyPort::MakeRuntime(const PlumePortRuntimeSource& source) const noexcept {
    (void)source;
    return plume_fixture_runtimes::Make<plume_fixture_runtimes::EmptyRuntime>();
}

Result<UniquePtr<PlumePortRuntime>>
PlumeFixtureTickPort::MakeRuntime(const PlumePortRuntimeSource& source) const noexcept {
    (void)source;
    if (tickFirst < 0) {
        return Result<UniquePtr<PlumePortRuntime>>::Failure(ErrorCode::InvalidArgument);
    }

    return plume_fixture_runtimes::Make<plume_fixture_runtimes::TickRuntime>(
        plume_fixture_runtimes::TickSettings{.scale = scale,
                                             .failInit = failInit,
                                             .reinitEvery = reinitEvery,
                                             .tickFirst = tickFirst,
                                             .tickLast = tickLast});
}

} // namespace rocks
