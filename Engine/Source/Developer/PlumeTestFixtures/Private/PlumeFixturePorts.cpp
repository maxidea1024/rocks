#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Object/TypeRegistry.h>
#include <Platform/Fatal.h>
#include <Plume/PlumeModule.h>
#include <Plume/PlumePortGpuDesc.h>
#include <Plume/PlumePortRegistry.h>
#include <Plume/PlumePortRoles.h>
#include <PlumeTestFixtures/PlumeFixtureClashPort.h>
#include <PlumeTestFixtures/PlumeFixtureLatePort.h>
#include <PlumeTestFixtures/PlumeFixtureLossyPort.generated.h>
#include <PlumeTestFixtures/PlumeFixtureOtherPort.generated.h>
#include <PlumeTestFixtures/PlumeFixturePort.generated.h>
#include <PlumeTestFixtures/PlumeFixturePorts.h>
#include <PlumeTestFixtures/PlumeFixtureRefreshPort.generated.h>
#include <PlumeTestFixtures/PlumeFixtureTickPort.generated.h>
#include <PlumeTestFixtures/PlumeTestFixtures.module.generated.h>

// 시험 포트 서술이다(Docs/Design/Plume/09-DataPorts/09.7-Pu8aPortFoundation.ko.md 9.7.6절).
namespace rocks {

namespace plume_fixture_ports {

namespace {

constexpr float ScaleDefault[] = {2.0f};
constexpr int32 EmitDefault[] = {1};

constexpr PlumePortArgument ScaleInputs[] = {
    {"value", "float", {"Plume.Fixture.Scale.Value", "Value to scale"}, ScaleDefault, {}},
};

constexpr PlumePortArgument ScaleOutputs[] = {
    {"result", "float", {"Plume.Fixture.Scale.Result", "Scaled value"}, {}, {}},
};

constexpr PlumePortArgument EmitInputs[] = {
    {"count", "int", {"Plume.Fixture.Emit.Count", "Number of entries to write"}, {}, EmitDefault},
};

constexpr PlumePortArgument TaggedOutputs[] = {
    {"result", "vec3", {"Plume.Fixture.Tagged.Result", "Tagged value"}, {}, {}},
};

constexpr PlumePortSpecifier TaggedSpecifiers[] = {
    {"Mode", "Linear"},
};

constexpr PlumePortArgument EchoInputs[] = {
    {"value", "float", {"Plume.Fixture.Echo.In", "Value"}, {}, {}},
};

constexpr PlumePortArgument EchoOutputs[] = {
    {"value", "float", {"Plume.Fixture.Echo.Out", "Same value"}, {}, {}},
};

// GpuOnly·SystemOnly·EmitterOnly·EventOnly·Counter 출력이다(대상·역할 시험 — 09.8.11절, 행 난수
// 카운터 시험 — 9.20.6절).
constexpr PlumePortArgument StageOutputs[] = {
    {"result", "float", {"Plume.Fixture.Stage.Result", "Value"}, {}, {}},
};

// CaseEcho 입출력이다: 대소문자만 다른 같은 이름(출력 key "value#Out" — PUD100 대소문자 무시).
constexpr PlumePortArgument CaseEchoInputs[] = {
    {"Value", "float", {"Plume.Fixture.CaseEcho.In", "Value"}, {}, {}},
};

constexpr PlumePortArgument CaseEchoOutputs[] = {
    {"value", "float", {"Plume.Fixture.CaseEcho.Out", "Same value"}, {}, {}},
};

// Mark 입력·specifier다(컴파일 태그 생성 시험 — 09.19-Pu8g2DebugDrawPort.ko.md 9.19.3절). 접두는
// Identifier specifier 값이고 서술 기본값은 빈 글이다(노드가 주지 않으면 접두 없음).
constexpr float MarkRadiusDefault[] = {10.0f};

constexpr PlumePortArgument MarkInputs[] = {
    {"Center", "vec3", {"Plume.Fixture.Mark.Center", "Center"}, {}, {}},
    {"Radius", "float", {"Plume.Fixture.Mark.Radius", "Radius"}, MarkRadiusDefault, {}},
    {"Visible", "bool", {"Plume.Fixture.Mark.Visible", "Visible"}, {}, {}},
};

constexpr PlumePortSpecifier MarkSpecifiers[] = {
    {"Identifier", ""},
};

// MakeCoord·ReadCoord 입출력이다(포트 함수 struct 출력 → struct 입력 연결 시험 — 09.21.6절
// PU8g4c 리뷰 R).
constexpr PlumePortArgument MakeCoordInputs[] = {
    {"value", "float", {"Plume.Fixture.MakeCoord.Value", "Value"}, {}, {}},
};

constexpr PlumePortArgument CoordArguments[] = {
    {"Coord", "PlumeMeshTriCoordinate", {"Plume.Fixture.Coord", "Triangle coordinate"}, {}, {}},
};

// Tick 포트 함수 입출력이다(9.10.9절 — 인스턴스 데이터 시험).
// Gather·Spread(가변 핀 시험 — Docs/Design/Plume/12-GameplayIntegration/
// 12.15-Pu11c1ChannelPorts.ko.md 12.15.3절)다.
constexpr PlumePortArgument GatherInputs[] = {
    {"scale", "float", {"Plume.Fixture.Gather.Scale", "Scale for the sum"}, {}, {}},
};

constexpr PlumePortArgument GatherOutputs[] = {
    {"sum", "float", {"Plume.Fixture.Gather.Sum", "Scaled sum of the variadic inputs"}, {}, {}},
};

constexpr PlumePortArgument SpreadInputs[] = {
    {"value", "float", {"Plume.Fixture.Spread.Value", "Value for every variadic output"}, {}, {}},
};

constexpr PlumePortArgument SpreadOutputs[] = {
    {"count", "float", {"Plume.Fixture.Spread.Count", "Number of variadic outputs"}, {}, {}},
};

constexpr StringView VariadicFloatTypes[] = {"float", "vec3"};

constexpr PlumePortArgument TickScaleInputs[] = {
    {"value", "float", {"Plume.FixtureTick.Scale.Value", "Value to scale"}, {}, {}},
};

constexpr PlumePortArgument TickResultOutputs[] = {
    {"result", "float", {"Plume.FixtureTick.Result", "Value"}, {}, {}},
};

const PlumePortFunction FixtureFunctions[] = {
    {.name = "Scale",
     .inputs = ScaleInputs,
     .outputs = ScaleOutputs,
     .specifiers = {},
     .description = {"Plume.Fixture.Scale", "Scales the value by the port scale"},
     .experimentalMessage = {},
     .version = PlumeFixtureScaleVersion,
     .targets = PlumePortTargets::Cpu | PlumePortTargets::Gpu,
     .roles = 0,
     .flags = PlumePortFunctionFlags::Member,
     .variadicTypes = {}},
    {.name = "Emit",
     .inputs = EmitInputs,
     .outputs = {},
     .specifiers = {},
     .description = {"Plume.Fixture.Emit", "Writes count entries"},
     .experimentalMessage = {},
     .version = 0,
     .targets = PlumePortTargets::Cpu | PlumePortTargets::Gpu,
     .roles = PlumePortRoleBit(PlumeScriptRole::ParticleSpawn) |
              PlumePortRoleBit(PlumeScriptRole::ParticleUpdate),
     .flags = PlumePortFunctionFlags::Member | PlumePortFunctionFlags::RequiresExecPin |
              PlumePortFunctionFlags::RequiresSerial,
     .variadicTypes = {}},
    {.name = "Tagged",
     .inputs = {},
     .outputs = TaggedOutputs,
     .specifiers = TaggedSpecifiers,
     .description = {"Plume.Fixture.Tagged", "Returns a value chosen by the Mode specifier"},
     .experimentalMessage = {},
     .version = 0,
     .targets = PlumePortTargets::Cpu,
     .roles = 0,
     .flags = PlumePortFunctionFlags::Member,
     .variadicTypes = {}},
    {.name = "Echo",
     .inputs = EchoInputs,
     .outputs = EchoOutputs,
     .specifiers = {},
     .description = {"Plume.Fixture.Echo", "Returns the input"},
     .experimentalMessage = {},
     .version = PlumeFixtureEchoVersion,
     .targets = PlumePortTargets::Cpu | PlumePortTargets::Gpu,
     .roles = 0,
     .flags = PlumePortFunctionFlags::Member,
     .variadicTypes = {}},
    {.name = "GpuOnly",
     .inputs = {},
     .outputs = StageOutputs,
     .specifiers = {},
     .description = {"Plume.Fixture.GpuOnly", "Runs only on the GPU"},
     .experimentalMessage = {},
     .version = 0,
     .targets = PlumePortTargets::Gpu,
     .roles = 0,
     .flags = PlumePortFunctionFlags::Member,
     .variadicTypes = {}},
    {.name = "SystemOnly",
     .inputs = {},
     .outputs = StageOutputs,
     .specifiers = {},
     .description = {"Plume.Fixture.SystemOnly", "Runs only in system scripts"},
     .experimentalMessage = {},
     .version = 0,
     .targets = PlumePortTargets::Cpu | PlumePortTargets::Gpu,
     .roles = PlumePortRoleBit(PlumeScriptRole::SystemSpawn) |
              PlumePortRoleBit(PlumeScriptRole::SystemUpdate),
     .flags = PlumePortFunctionFlags::Member,
     .variadicTypes = {}},
    {.name = "EmitterOnly",
     .inputs = {},
     .outputs = StageOutputs,
     .specifiers = {},
     .description = {"Plume.Fixture.EmitterOnly", "Runs only in emitter update scripts"},
     .experimentalMessage = {},
     .version = 0,
     .targets = PlumePortTargets::Cpu | PlumePortTargets::Gpu,
     .roles = PlumePortRoleBit(PlumeScriptRole::EmitterUpdate),
     .flags = PlumePortFunctionFlags::Member,
     .variadicTypes = {}},
    {.name = "EventOnly",
     .inputs = {},
     .outputs = StageOutputs,
     .specifiers = {},
     .description = {"Plume.Fixture.EventOnly", "Runs only in event handler scripts"},
     .experimentalMessage = {},
     .version = 0,
     .targets = PlumePortTargets::Cpu | PlumePortTargets::Gpu,
     .roles = PlumePortRoleBit(PlumeScriptRole::ParticleEvent),
     .flags = PlumePortFunctionFlags::Member,
     .variadicTypes = {}},
    {.name = "CaseEcho",
     .inputs = CaseEchoInputs,
     .outputs = CaseEchoOutputs,
     .specifiers = {},
     .description = {"Plume.Fixture.CaseEcho", "Returns the input"},
     .experimentalMessage = {},
     .version = 0,
     .targets = PlumePortTargets::Cpu | PlumePortTargets::Gpu,
     .roles = 0,
     .flags = PlumePortFunctionFlags::Member,
     .variadicTypes = {}},
    {.name = "Mark",
     .inputs = MarkInputs,
     .outputs = {},
     .specifiers = MarkSpecifiers,
     .description = {"Plume.Fixture.Mark", "Leaves compile tags for its inputs"},
     .experimentalMessage = {},
     .version = 0,
     .targets = PlumePortTargets::Cpu,
     .roles = 0,
     .flags = PlumePortFunctionFlags::Member | PlumePortFunctionFlags::RequiresExecPin |
              PlumePortFunctionFlags::CompileTagGenerator,
     .variadicTypes = {}},
    {.name = "Counter",
     .inputs = {},
     .outputs = StageOutputs,
     .specifiers = {},
     .description = {"Plume.Fixture.Counter", "Returns the row random counter"},
     .experimentalMessage = {},
     .version = 0,
     .targets = PlumePortTargets::Cpu,
     .roles = 0,
     .flags = PlumePortFunctionFlags::Member | PlumePortFunctionFlags::UsesRandomCounter,
     .variadicTypes = {}},
    {.name = "MakeCoord",
     .inputs = MakeCoordInputs,
     .outputs = CoordArguments,
     .specifiers = {},
     .description = {"Plume.Fixture.MakeCoord", "Makes a triangle coordinate from the value"},
     .experimentalMessage = {},
     .version = 0,
     .targets = PlumePortTargets::Cpu,
     .roles = 0,
     .flags = PlumePortFunctionFlags::Member,
     .variadicTypes = {}},
    {.name = "ReadCoord",
     .inputs = CoordArguments,
     .outputs = StageOutputs,
     .specifiers = {},
     .description = {"Plume.Fixture.ReadCoord", "Folds a triangle coordinate into one value"},
     .experimentalMessage = {},
     .version = 0,
     .targets = PlumePortTargets::Cpu,
     .roles = 0,
     .flags = PlumePortFunctionFlags::Member,
     .variadicTypes = {}},
    {.name = "Gather",
     .inputs = GatherInputs,
     .outputs = GatherOutputs,
     .specifiers = {},
     .description = {"Plume.Fixture.Gather", "Sums the variadic inputs"},
     .experimentalMessage = {},
     .version = 0,
     .targets = PlumePortTargets::Cpu,
     .roles = 0,
     .flags = PlumePortFunctionFlags::Member | PlumePortFunctionFlags::VariadicInputs,
     .variadicTypes = VariadicFloatTypes},
    {.name = "Spread",
     .inputs = SpreadInputs,
     .outputs = SpreadOutputs,
     .specifiers = {},
     .description = {"Plume.Fixture.Spread", "Writes one value to every variadic output"},
     .experimentalMessage = {},
     .version = 0,
     .targets = PlumePortTargets::Cpu,
     .roles = 0,
     .flags = PlumePortFunctionFlags::Member | PlumePortFunctionFlags::VariadicOutputs,
     .variadicTypes = VariadicFloatTypes},
};

// 시험용 GPU 서술이다(08.28-Pu9g1PortGpuFunctions.ko.md 8.28.1절). include는 원문 글 시험만 쓰는
// 가상 경로라 셰이더로 컴파일하지 않는다.
constexpr PlumePortGpuFunction FixtureGpuFunctions[] = {
    {"Scale", "PlumeFixturePort_Scale"},
    {"Emit", "PlumeFixturePort_Emit"},
    {"Echo", "PlumeFixturePort_Echo"},
    {"GpuOnly", "PlumeFixturePort_GpuOnly"},
    {"SystemOnly", "PlumeFixturePort_SystemOnly"},
    {"EmitterOnly", "PlumeFixturePort_EmitterOnly"},
    {"EventOnly", "PlumeFixturePort_EventOnly"},
    {"CaseEcho", "PlumeFixturePort_CaseEcho"},
};

constexpr PlumePortGpuDesc FixtureGpu{"/Engine/Private/Plume/Ports/Tests/PlumeFixturePort.rsh", 2,
                                      FixtureGpuFunctions};

constexpr PlumePortArgument OtherOutputs[] = {
    {"result", "float", {"Plume.FixtureOther.Value.Result", "Value"}, {}, {}},
};

const PlumePortFunction OtherFunctions[] = {
    {.name = "Value",
     .inputs = {},
     .outputs = OtherOutputs,
     .specifiers = {},
     .description = {"Plume.FixtureOther.Value", "Returns a value"},
     .experimentalMessage = {},
     .version = PlumeFixtureOtherValueVersion,
     .targets = PlumePortTargets::Cpu,
     .roles = 0,
     .flags = PlumePortFunctionFlags::Member,
     .variadicTypes = {}},
};

const PlumePortFunction TickFunctions[] = {
    {.name = "Scale",
     .inputs = TickScaleInputs,
     .outputs = TickResultOutputs,
     .specifiers = {},
     .description = {"Plume.FixtureTick.Scale", "Scales the value by the instance scale"},
     .experimentalMessage = {},
     .version = 0,
     .targets = PlumePortTargets::Cpu,
     .roles = 0,
     .flags = PlumePortFunctionFlags::Member,
     .variadicTypes = {}},
    {.name = "InitCount",
     .inputs = {},
     .outputs = TickResultOutputs,
     .specifiers = {},
     .description = {"Plume.FixtureTick.InitCount", "Returns the initialization number"},
     .experimentalMessage = {},
     .version = 0,
     .targets = PlumePortTargets::Cpu,
     .roles = 0,
     .flags = PlumePortFunctionFlags::Member,
     .variadicTypes = {}},
    {.name = "PreTicks",
     .inputs = {},
     .outputs = TickResultOutputs,
     .specifiers = {},
     .description = {"Plume.FixtureTick.PreTicks", "Returns the pre-simulation tick count"},
     .experimentalMessage = {},
     .version = 0,
     .targets = PlumePortTargets::Cpu,
     .roles = 0,
     .flags = PlumePortFunctionFlags::Member,
     .variadicTypes = {}},
};

constexpr PlumePortPinRename ScaleRenames[] = {
    {"in", "value"},
};

// 잘못된 이름 바꿈 시험 자리다(9.13.9절): 판 0의 옛 이름 Retired는 없는 함수로, Stale은 판을
// 올리지 않는 함수 Tagged(판 0)로 바꾼다. 둘 다 판 올림이 InvalidArgument로 실패해야 한다.
constexpr StringView RetiredFunction = "Retired";
constexpr StringView RetiredTarget = "Vanished";
constexpr StringView StaleFunction = "Stale";
constexpr StringView StaleTarget = "Tagged";

// Scale 판 0 → 1: 입력 in을 value로 바꾼다. 다른 함수·판은 올리지 못한다(Echo 판 0 → 1은 갱신
// 없음 — NoUpgrade 시험). Retired·Stale은 잘못된 이름 바꿈이다.
Result<bool> FixtureUpgrade(StringView function, uint32 from, PlumePortCallUpgrade& edit) noexcept {
    if (from == 0 && function == RetiredFunction) {
        edit.renamedTo = RetiredTarget;
        return Result<bool>::Success(true);
    }

    if (from == 0 && function == StaleFunction) {
        edit.renamedTo = StaleTarget;
        return Result<bool>::Success(true);
    }

    if (function != "Scale" || from != 0) {
        return Result<bool>::Success(false);
    }

    for (const PlumePortPinRename& rename : ScaleRenames) {
        if (auto pushed = edit.renames.TryPushBack(rename); !pushed) {
            return Result<bool>::Failure(pushed.Error());
        }
    }

    return Result<bool>::Success(true);
}

} // namespace

} // namespace plume_fixture_ports

bool PlumeFixturePort::Equals(const PlumeDataPort& other) const noexcept {
    const auto& fixture = static_cast<const PlumeFixturePort&>(other);
    return fixture.scale == scale && fixture.dependsOn.View() == dependsOn.View() &&
           fixture.loadAsset == loadAsset;
}

bool PlumeFixtureOtherPort::Equals(const PlumeDataPort& other) const noexcept {
    (void)other;
    return true;
}

bool PlumeFixtureClashPort::Equals(const PlumeDataPort& other) const noexcept {
    (void)other;
    return true;
}

bool PlumeFixtureLatePort::Equals(const PlumeDataPort& other) const noexcept {
    (void)other;
    return true;
}

Result<void> PlumeFixturePort::CopyToInternal(const PlumePortCopyTarget& target,
                                              PlumeDataPort& destination) const noexcept {
    (void)target;
    auto& fixture = static_cast<PlumeFixturePort&>(destination);
    fixture.scale = scale;
    if (auto assigned = fixture.loadAsset.TryAssign(loadAsset); !assigned) {
        return assigned;
    }

    return fixture.dependsOn.TryAssign(dependsOn.View());
}

Result<void> PlumeFixturePort::EmitterDependencies(Array<String>& out) const noexcept {
    if (dependsOn.IsEmpty()) {
        return Result<void>::Success();
    }

    String name(out.GetAllocator());
    if (auto assigned = name.TryAssign(dependsOn.View()); !assigned) {
        return assigned;
    }

    return out.TryPushBack(Move(name));
}

Result<void>
PlumeFixturePort::CollectLoadDependencies(Array<SoftObjectRef<Object>>& out) const noexcept {
    if (loadAsset.IsNull()) {
        return Result<void>::Success();
    }

    SoftObjectRef<Object> value(out.GetAllocator());
    if (auto assigned = value.TryAssign(loadAsset); !assigned) {
        return assigned;
    }

    return out.TryPushBack(Move(value));
}

Result<void> PlumeFixtureOtherPort::CopyToInternal(const PlumePortCopyTarget& target,
                                                   PlumeDataPort& destination) const noexcept {
    (void)target;
    (void)destination;
    return Result<void>::Success();
}

Result<void> PlumeFixtureClashPort::CopyToInternal(const PlumePortCopyTarget& target,
                                                   PlumeDataPort& destination) const noexcept {
    (void)target;
    (void)destination;
    return Result<void>::Success();
}

Result<void> PlumeFixtureLatePort::CopyToInternal(const PlumePortCopyTarget& target,
                                                  PlumeDataPort& destination) const noexcept {
    (void)target;
    (void)destination;
    return Result<void>::Success();
}

bool PlumeFixtureLossyPort::Equals(const PlumeDataPort& other) const noexcept {
    return static_cast<const PlumeFixtureLossyPort&>(other).scale == scale;
}

bool PlumeFixtureTickPort::Equals(const PlumeDataPort& other) const noexcept {
    const auto& tick = static_cast<const PlumeFixtureTickPort&>(other);
    return tick.scale == scale && tick.failInit == failInit && tick.reinitEvery == reinitEvery &&
           tick.tickFirst == tickFirst && tick.tickLast == tickLast;
}

Result<void> PlumeFixtureTickPort::CopyToInternal(const PlumePortCopyTarget& target,
                                                  PlumeDataPort& destination) const noexcept {
    (void)target;
    auto& tick = static_cast<PlumeFixtureTickPort&>(destination);
    tick.scale = scale;
    tick.failInit = failInit;
    tick.reinitEvery = reinitEvery;
    tick.tickFirst = tickFirst;
    tick.tickLast = tickLast;
    return Result<void>::Success();
}

Result<void> PlumeFixtureLossyPort::CopyToInternal(const PlumePortCopyTarget& target,
                                                   PlumeDataPort& destination) const noexcept {
    (void)target;
    (void)destination;
    return Result<void>::Success();
}

const PlumePortClassDesc& PlumeFixturePortDesc() noexcept {
    static const PlumePortClassDesc desc{.objectType = TypeIdOf<PlumeFixturePort>(),
                                         .memberPinName = "Fixture",
                                         .functions = plume_fixture_ports::FixtureFunctions,
                                         .targets = PlumePortTargets::Cpu | PlumePortTargets::Gpu,
                                         .upgrade = plume_fixture_ports::FixtureUpgrade,
                                         .instanceDataSize = 0,
                                         .runtime = PlumePortRuntimeFlags::None,
                                         .classFlags = PlumePortClassFlags::None,
                                         .issueKinds = {},
                                         .collectIssues = nullptr,
                                         .gpu = &plume_fixture_ports::FixtureGpu};
    return desc;
}

const PlumePortClassDesc& PlumeFixtureOtherPortDesc() noexcept {
    static const PlumePortClassDesc desc{.objectType = TypeIdOf<PlumeFixtureOtherPort>(),
                                         .memberPinName = "Other",
                                         .functions = plume_fixture_ports::OtherFunctions,
                                         .targets = PlumePortTargets::Cpu,
                                         .upgrade = nullptr,
                                         .instanceDataSize = 0,
                                         .runtime = PlumePortRuntimeFlags::None,
                                         .classFlags = PlumePortClassFlags::None,
                                         .issueKinds = {},
                                         .collectIssues = nullptr};
    return desc;
}

const PlumePortClassDesc& PlumeFixtureTickPortDesc() noexcept {
    static const PlumePortClassDesc desc{
        .objectType = TypeIdOf<PlumeFixtureTickPort>(),
        .memberPinName = "Tick",
        .functions = plume_fixture_ports::TickFunctions,
        .targets = PlumePortTargets::Cpu,
        .upgrade = nullptr,
        .instanceDataSize = PlumeFixtureTickDataSize,
        .runtime = PlumePortRuntimeFlags::PreTick | PlumePortRuntimeFlags::PostTick |
                   PlumePortRuntimeFlags::TickGroups | PlumePortRuntimeFlags::FrameEnd,
        .classFlags = PlumePortClassFlags::None,
        .issueKinds = {},
        .collectIssues = nullptr};
    return desc;
}

const PlumePortClassDesc& PlumeFixtureRefreshPortDesc() noexcept {
    static const PlumePortClassDesc desc{
        .objectType = TypeIdOf<PlumeFixtureRefreshPort>(),
        .memberPinName = "Refresh",
        .functions = plume_fixture_ports::TickFunctions,
        .targets = PlumePortTargets::Cpu,
        .upgrade = nullptr,
        .instanceDataSize = PlumeFixtureTickDataSize,
        .runtime = PlumePortRuntimeFlags::PreTick | PlumePortRuntimeFlags::PostTick |
                   PlumePortRuntimeFlags::TickGroups | PlumePortRuntimeFlags::RefreshInPlace,
        .classFlags = PlumePortClassFlags::None,
        .issueKinds = {},
        .collectIssues = nullptr};
    return desc;
}

Result<void> RegisterPlumeTestFixturesTypes(ModuleRegistration& registration) noexcept {
    return generated::PlumeTestFixtures::RegisterModuleTypes(registration);
}

namespace plume_fixture_ports {

namespace {

PlumeFixturePortTypes RegisterFixturePorts() noexcept {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    if (!RegisterPlumeTypes(modules) || !RegisterPlumeTestFixturesTypes(modules)) {
        platform::Fatal("Plume fixture port types were not registered");
    }

    auto port = PlumePortRegistry::Register(types, PlumeFixturePortDesc());
    auto other = PlumePortRegistry::Register(types, PlumeFixtureOtherPortDesc());
    auto tick = PlumePortRegistry::Register(types, PlumeFixtureTickPortDesc());
    auto refresh = PlumePortRegistry::Register(types, PlumeFixtureRefreshPortDesc());
    if (!port || !other || !tick || !refresh) {
        platform::Fatal("Plume fixture ports were not registered");
    }

    if (!modules.Unregister()) {
        platform::Fatal("Plume fixture port types were not unregistered");
    }

    return PlumeFixturePortTypes{.port = port.Value(),
                                 .other = other.Value(),
                                 .tick = tick.Value(),
                                 .refresh = refresh.Value()};
}

} // namespace

} // namespace plume_fixture_ports

PlumeFixturePortTypes PlumeEnsureFixturePorts() noexcept {
    // 프로세스에 한 번 등록한다(정적 초기화는 스레드 안전).
    static const PlumeFixturePortTypes types = plume_fixture_ports::RegisterFixturePorts();
    return types;
}

} // namespace rocks
