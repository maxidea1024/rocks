#include <Collision/CollisionTypes.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <EnginePlume/CollisionQueryPort.generated.h>
#include <EnginePlume/CollisionQueryPort.h>
#include <EnginePlume/EnginePlumePorts.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Thread.h>
#include <Plume/PlumeCompiledSpecifierData.h>
#include <Plume/PlumePortBindInfo.h>
#include <Plume/PlumePortCallUpgrade.h>
#include <Plume/PlumePortClassDesc.h>
#include <Plume/PlumePortCopy.h>
#include <Plume/PlumePortRegistry.h>
#include <Plume/PlumePortRuntimeSource.h>
#include <Plume/PlumeSimSeeds.h>
#include <Plume/PlumeSystemBatch.h>
#include <Plume/PlumeTypeRegistry.h>
#include <TestSupport/Test.h>

#include "EnginePlumeCollisionQueryHarness.h"
#include "EnginePlumeCollisionQueryWorld.h"
#include "EnginePlumeDebugDrawSwitchAllocator.h"

// PU8g5 CollisionQueryPort 시험이다(Docs/Design/Plume/09-DataPorts/
// 09.22-Pu8g5CollisionQueryPort.ko.md 9.22.8절): 등록(서술·enum·판 올리기·포트 객체·결합), 동기
// 질의(hit 값·질의 인자·hit 없음·입력 검사 경고·스레드 검사), 할당·질의 실패. 실행 객체는 물리
// World 효과 인스턴스에 직접 붙인다. 비동기 함수는 EnginePlumeCollisionQueryAsyncTests.cpp, World
// 흐름은 PlumeCook 시험(PUD411)이 본다.
namespace engine_plume_collision_query_port_tests_file {

using namespace rocks;
using namespace rocks::engine_plume_collision_test;
using rocks::engine_plume_debug_draw_test::DebugDrawSwitchAllocator;
namespace names = rocks::collision_query_port;

namespace {

constexpr usize FunctionCount = 2;
constexpr usize VisibleChannels = 8;
constexpr uint32 OldestVersion = 0;
constexpr StringView GpuFunction = "QuerySceneDepthGPU";
constexpr double PositionTolerance = 1.0e-3;
constexpr float TraceTop = 100.0f;
constexpr float TraceBottom = -300.0f;
constexpr float PlainBoxX = 2000.0f;
constexpr float ComplexBoxX = 4000.0f;
constexpr float OutsideX = 8000.0f;
constexpr float InsideZ = -50.0f;
constexpr int32 TooHighChannel = static_cast<int32>(CollisionChannelCount);
constexpr int32 NegativeChannel = -1;
// quiet NaN과 −inf의 float bit다.
constexpr uint32 NaNBits = 0x7FC00000u;
constexpr uint32 NegativeInfinityBits = 0xFF800000u;
// 가짜 장면이 돌려주는 hit 값이다(SyncParams).
constexpr double ScriptedFriction = 0.25;
constexpr double ScriptedRestitution = 0.5;
constexpr uint8 ScriptedSurface = 7;
constexpr float ScriptedX = 1.0f;
constexpr float ScriptedY = 2.0f;
constexpr float ScriptedZ = 3.0f;

constexpr const char* NonFiniteWarning = "Plume CollisionQuery in system {System} got a non-finite "
                                         "trace position; the trace is skipped";
constexpr const char* ChannelWarning =
    "Plume CollisionQuery in system {System} got trace channel {Channel} outside the collision "
    "channels; the trace is skipped";
constexpr const char* TraceFailedWarning =
    "Plume CollisionQuery in system {System} trace failed ({Error}); the trace reports no hit";
constexpr const char* DroppedWarning =
    "Plume CollisionQuery in system {System} could not store {Count} trace results ({Error}); the "
    "results are dropped";

// 서술 차례의 핀 이름·타입이다(9.22.2절 표).
struct ExpectedArgument {
    StringView name;
    StringView type;
};

constexpr ExpectedArgument SyncInputs[] = {
    {"TraceStartWorld", "position"},
    {"TraceEndWorld", "position"},
    {"TraceChannel", names::ChannelTypeName},
    {"SkipTrace", "bool"},
    {"TraceComplex", "bool"},
};

constexpr ExpectedArgument SyncOutputs[] = {
    {"CollisionValid", "bool"},
    {"IsTraceInsideMesh", "bool"},
    {"CollisionPosWorld", "position"},
    {"CollisionNormal", "vec3"},
    {"CollisionMaterialFriction", "float"},
    {"CollisionMaterialRestitution", "float"},
    {"CollisionMaterialIndex", "int"},
};

constexpr StringView FirstChannelNames[VisibleChannels] = {
    "WorldStatic", "WorldDynamic", "Pawn",    "Visibility",
    "Camera",      "PhysicsBody",  "Vehicle", "Destructible",
};

bool Near(float value, double expected) noexcept {
    return math::Abs(static_cast<double>(value) - expected) <= PositionTolerance;
}

bool NearVec(const Vec3& value, const Vec3& expected) noexcept {
    return Near(value.x, expected.x) && Near(value.y, expected.y) && Near(value.z, expected.z);
}

// (x, y) 위에서 아래로 쏘는 한 행이다(바닥 윗면 z = 0을 지난다).
TraceRow Down(float x, float y = 0.0f) noexcept {
    TraceRow row;
    row.start = Vec3(x, y, TraceTop);
    row.end = Vec3(x, y, TraceBottom);
    return row;
}

const PlumePortClassDesc* CollisionDesc(PlumeTypeId& type) noexcept {
    plume_hand_test::Need(RegisterEnginePlumePorts().IsOk(),
                          "Plume engine ports were not registered");
    auto found = PlumeTypeRegistry::Find(names::Type);
    plume_hand_test::Need(static_cast<bool>(found), "CollisionQueryPort type is missing");
    type = found.Value();
    return PlumePortRegistry::Find(type);
}

// 인자 목록이 expected와 같은 이름·타입·설명 key 차례인가. 성분 수를 components에 더한다.
bool ArgumentsMatch(Span<const PlumePortArgument> arguments, Span<const ExpectedArgument> expected,
                    uint32& components) noexcept {
    if (arguments.Size() != expected.Size()) {
        return false;
    }

    for (usize index = 0; index < arguments.Size(); ++index) {
        const PlumePortArgument& argument = arguments[index];
        auto type = PlumeTypeRegistry::Find(argument.type);
        const PlumeTypeLayout* layout = type ? PlumeTypeRegistry::Layout(type.Value()) : nullptr;
        if (argument.name != expected[index].name || argument.type != expected[index].type ||
            layout == nullptr ||
            !argument.description.key.StartsWith("Plume.CollisionQueryPort.") ||
            !argument.description.key.EndsWith(argument.name) ||
            argument.description.source.IsEmpty()) {
            return false;
        }

        components +=
            static_cast<uint32>(layout->floatOffsets.Size() + layout->int32Offsets.Size());
    }

    return true;
}

// 바닥(재질 0.4·0.6·3, Camera 무시)·기본 재질 상자·complex 전용 상자를 놓는다.
bool SpawnBoxes(CollisionWorldRig& rig) noexcept {
    CollisionBoxSpec floor;
    floor.center = Vec3d(0.0, 0.0, -50.0);
    floor.material = FloorMaterial();
    floor.ignoredChannel = static_cast<int32>(CollisionChannel::Camera);
    CollisionBoxSpec plain;
    plain.center = Vec3d(PlainBoxX, 0.0, -50.0);
    CollisionBoxSpec complex;
    complex.center = Vec3d(ComplexBoxX, 0.0, -50.0);
    complex.complexOnly = true;
    return !rig.SpawnBox(floor).IsNull() && !rig.SpawnBox(plain).IsNull() &&
           !rig.SpawnBox(complex).IsNull();
}

// 다른 스레드에서 한 행을 부른 결과다(SyncThread).
struct ThreadCall {
    CollisionQueryHarness* harness = nullptr;
    TraceRow row;
    bool async = false;
    PortVmResult result;
};

PortVmResult RunOnOtherThread(CollisionQueryHarness& harness, const TraceRow& row,
                              bool async) noexcept {
    ThreadCall call;
    call.harness = &harness;
    call.row = row;
    call.async = async;
    platform::Thread thread;
    plume_hand_test::Need(thread.Start(
                              [](void* context) noexcept {
                                  auto& value = *static_cast<ThreadCall*>(context);
                                  value.result = value.harness->Run(
                                      value.async, Span<const TraceRow>(&value.row, 1));
                              },
                              &call) == platform::ThreadStatus::Success,
                          "collision query test thread did not start");
    plume_hand_test::Need(thread.Join() == platform::ThreadStatus::Success,
                          "collision query test thread did not join");
    return Move(call.result);
}

} // namespace

// 등록: 서술(멤버 핀·데이터 크기·CPU·runtime flag PreTick|PostTick|FrameEnd·두 함수의 판·flag·핀
// 이름·타입·설명 key·성분 수), enum PlumeCollisionChannel 64개(이름·값·8–63 숨김), 판 올리기(두
// 이름 판 0–5 참, 판 6·GPU 이름 거짓).
TEST(EnginePlumeCollisionQueryPort_Desc) {
    PlumeTypeId type;
    const PlumePortClassDesc* desc = CollisionDesc(type);
    REQUIRE(desc != nullptr);
    REQUIRE(RegisterEnginePlumePorts());
    auto byObject = PlumePortRegistry::FindByObjectType(TypeIdOf<CollisionQueryPort>());
    REQUIRE(byObject);
    CHECK(byObject.Value() == type);
    CHECK(desc->memberPinName == names::MemberPin);
    CHECK(desc->instanceDataSize == sizeof(CollisionQueryPortInstanceData));
    CHECK(desc->targets == PlumePortTargets::Cpu);
    CHECK(desc->runtime == (PlumePortRuntimeFlags::PreTick | PlumePortRuntimeFlags::PostTick |
                            PlumePortRuntimeFlags::FrameEnd));
    CHECK(desc->classFlags == PlumePortClassFlags::None);
    REQUIRE(desc->upgrade != nullptr);
    REQUIRE(desc->functions.Size() == FunctionCount);

    const StringView functionNames[FunctionCount] = {names::SyncTrace, names::AsyncTrace};
    for (usize index = 0; index < FunctionCount; ++index) {
        const PlumePortFunction& function = desc->functions[index];
        const bool async = index == 1;
        CHECK(function.name == functionNames[index]);
        CHECK(function.version == names::FunctionVersion);
        CHECK(function.targets == PlumePortTargets::Cpu);
        CHECK(function.roles == 0);
        CHECK(function.flags ==
              (PlumePortFunctionFlags::Member | PlumePortFunctionFlags::RequiresSerial));
        CHECK(function.specifiers.IsEmpty());
        CHECK(function.description.key.StartsWith("Plume.CollisionQueryPort."));
        CHECK(function.description.key.EndsWith(function.name));
        CHECK(!function.description.source.IsEmpty());
        CHECK(function.experimentalMessage.source.IsEmpty());
        uint32 inputs = 0;
        uint32 outputs = 0;
        const usize shift = async ? 1 : 0;
        REQUIRE(function.inputs.Size() == shift + 5);
        REQUIRE(function.outputs.Size() == shift + 7);
        if (async) {
            CHECK(function.inputs[0].name == "PreviousFrameQueryID");
            CHECK(function.inputs[0].type == "int");
            CHECK(function.outputs[0].name == "NextFrameQueryID");
            CHECK(function.outputs[0].type == "int");
            inputs = 1;
            outputs = 1;
        }

        CHECK(ArgumentsMatch(function.inputs.Slice(shift, 5), SyncInputs, inputs));
        CHECK(ArgumentsMatch(function.outputs.Slice(shift, 7), SyncOutputs, outputs));
        CHECK(inputs == (async ? names::AsyncInputs : names::SyncInputs));
        CHECK(outputs == (async ? names::AsyncOutputs : names::SyncOutputs));
    }

    auto channelType = PlumeTypeRegistry::Find(names::ChannelTypeName);
    REQUIRE(channelType);
    const Span<const PlumeEnumValue> channels = PlumeTypeRegistry::EnumValues(channelType.Value());
    REQUIRE(channels.Size() == CollisionChannelCount);
    for (usize index = 0; index < channels.Size(); ++index) {
        CHECK(channels[index].value == static_cast<int32>(index));
        CHECK(channels[index].hidden == (index >= VisibleChannels));
        if (index < VisibleChannels) {
            CHECK(channels[index].name == FirstChannelNames[index]);
        }
    }

    CHECK(channels[8].name == "EngineTraceChannel1");
    CHECK(channels[13].name == "EngineTraceChannel6");
    CHECK(channels[14].name == "GameTraceChannel1");
    CHECK(channels[CollisionChannelCount - 1].name == "GameTraceChannel50");

    Array<PlumePortSpecifierValue> specifiers(engine_plume_port_vm_test::PortVmAllocator());
    NamePool pool(engine_plume_port_vm_test::PortVmAllocator());
    REQUIRE(pool.Initialize());
    PlumePortCallUpgrade edit(engine_plume_port_vm_test::PortVmAllocator(), specifiers, pool);
    for (const StringView name : functionNames) {
        for (uint32 version = OldestVersion; version < names::FunctionVersion; ++version) {
            auto upgraded = desc->upgrade(name, version, edit);
            REQUIRE(upgraded);
            CHECK(upgraded.Value());
        }

        auto latest = desc->upgrade(name, names::FunctionVersion, edit);
        REQUIRE(latest);
        CHECK(!latest.Value());
    }

    auto gpu = desc->upgrade(GpuFunction, OldestVersion, edit);
    REQUIRE(gpu);
    CHECK(!gpu.Value());
    CHECK(edit.renames.IsEmpty());
    CHECK(edit.renamedTo.IsEmpty());
    CHECK(specifiers.IsEmpty());
}

// 포트 객체(칸 없음 — 같은 class면 같고 복사는 성공)와 결합 규칙: 두 함수는 판 6·정한 성분 수·
// specifier 없음일 때만 되고, 다르면(판·입력·출력 수·specifier·모르는 이름·데이터 없음) NotFound다.
TEST(EnginePlumeCollisionQueryPort_ObjectAndBind) {
    CollisionWorldRig rig;
    REQUIRE(rig.started);
    ObjectRegistry& registry = rig.world->Objects();
    auto first =
        registry.NewObject<CollisionQueryPort>(rig.world->Access(), TypeIdOf<CollisionQueryPort>());
    auto second =
        registry.NewObject<CollisionQueryPort>(rig.world->Access(), TypeIdOf<CollisionQueryPort>());
    REQUIRE((first && second));
    RootRef<CollisionQueryPort> firstRoot = Move(first.Value());
    RootRef<CollisionQueryPort> secondRoot = Move(second.Value());
    CHECK(PlumeCopyPort(registry, rig.world->Access(), firstRoot.Handle(), secondRoot.Handle()));
    auto writable =
        registry.ResolveForWrite<CollisionQueryPort>(rig.world->Access(), firstRoot.Handle());
    REQUIRE(writable);
    auto pointer = writable.Value().Get();
    REQUIRE(pointer);
    const CollisionQueryPort* port = pointer.Value();
    auto otherWritable =
        registry.ResolveForWrite<CollisionQueryPort>(rig.world->Access(), secondRoot.Handle());
    REQUIRE(otherWritable);
    auto otherPointer = otherWritable.Value().Get();
    REQUIRE(otherPointer);
    CHECK(port->Equals(*otherPointer.Value()));
    auto made = port->MakeRuntime(PlumePortRuntimeSource{});
    REQUIRE(made);
    REQUIRE(made.Value() != nullptr);

    PlumeSystemInstance* instance = rig.AddEffectAt(Vec3d::Zero());
    REQUIRE(instance != nullptr);
    SystemAllocator allocator;
    const CollisionQueryPortRuntime runtime(allocator);
    CollisionQueryHarness harness(runtime, instance);
    REQUIRE(harness.initialized);
    const auto bind = [&](StringView function, uint32 version, uint32 inputs, uint32 outputs,
                          Span<const PlumeCompiledSpecifierData> specifiers = {},
                          void* data = nullptr) noexcept {
        PlumePortBindInfo info;
        info.function = function;
        info.functionVersion = version;
        info.inputCount = inputs;
        info.outputCount = outputs;
        info.specifiers = specifiers;
        return runtime.Bind(info, data != nullptr ? data : harness.storage);
    };
    CHECK(bind(names::SyncTrace, names::FunctionVersion, names::SyncInputs, names::SyncOutputs));
    CHECK(bind(names::AsyncTrace, names::FunctionVersion, names::AsyncInputs, names::AsyncOutputs));
    CHECK(bind(names::SyncTrace, names::FunctionVersion - 1, names::SyncInputs, names::SyncOutputs)
              .Error() == ErrorCode::NotFound);
    CHECK(bind(names::SyncTrace, names::FunctionVersion, names::AsyncInputs, names::SyncOutputs)
              .Error() == ErrorCode::NotFound);
    CHECK(bind(names::AsyncTrace, names::FunctionVersion, names::AsyncInputs, names::SyncOutputs)
              .Error() == ErrorCode::NotFound);
    CHECK(
        bind(GpuFunction, names::FunctionVersion, names::SyncInputs, names::SyncOutputs).Error() ==
        ErrorCode::NotFound);
    PlumeCompiledSpecifierData specifier(allocator);
    REQUIRE(specifier.key.TryAppend("Key"));
    CHECK(bind(names::SyncTrace, names::FunctionVersion, names::SyncInputs, names::SyncOutputs,
               Span<const PlumeCompiledSpecifierData>(&specifier, 1))
              .Error() == ErrorCode::NotFound);
    PlumePortBindInfo info;
    info.function = names::SyncTrace;
    info.functionVersion = names::FunctionVersion;
    info.inputCount = names::SyncInputs;
    info.outputCount = names::SyncOutputs;
    CHECK(runtime.Bind(info, nullptr).Error() == ErrorCode::NotFound);
}

// 동기 hit: 바닥(0.4·0.6·3) 윗면 위치·법선 (0,0,1)·재질 값, 기본 재질 상자 0.7·0.3·0, complex 전용
// 상자는 TraceComplex일 때만 맞는다. 시작이 상자 안이면 IsTraceInsideMesh와 시작점이다. 행마다
// 답한다.
TEST(EnginePlumeCollisionQueryPort_SyncHit) {
    CollisionWorldRig rig;
    REQUIRE(rig.started);
    REQUIRE(SpawnBoxes(rig));
    PlumeSystemInstance* instance = rig.AddEffectAt(Vec3d::Zero());
    REQUIRE(instance != nullptr);
    REQUIRE(instance->LwcTile() == Vec3::Zero());
    SystemAllocator allocator;
    const CollisionQueryPortRuntime runtime(allocator);
    CollisionQueryHarness harness(runtime, instance);
    REQUIRE(harness.initialized);

    const TraceOut floor = harness.Sync(Down(0.0f));
    CHECK(floor.valid && !floor.inside);
    CHECK(NearVec(floor.position, Vec3::Zero()));
    CHECK(NearVec(floor.normal, Vec3(0.0f, 0.0f, 1.0f)));
    CHECK(floor.friction == static_cast<float>(FloorFriction));
    CHECK(floor.restitution == static_cast<float>(FloorRestitution));
    CHECK(floor.surface == FloorSurface);

    TraceRow complexRow = Down(ComplexBoxX);
    complexRow.complex = true;
    const TraceRow rows[] = {Down(0.0f, 10.0f), Down(PlainBoxX), Down(ComplexBoxX), complexRow};
    const PortVmResult result = harness.Run(false, rows);
    REQUIRE(result.ran);
    const TraceOut first = ReadOut(result, 0, false);
    const TraceOut plain = ReadOut(result, 1, false);
    const TraceOut simple = ReadOut(result, 2, false);
    const TraceOut complex = ReadOut(result, 3, false);
    CHECK(first.valid && NearVec(first.position, Vec3(0.0f, 10.0f, 0.0f)));
    CHECK(first.surface == FloorSurface);
    CHECK(plain.valid && NearVec(plain.position, Vec3(PlainBoxX, 0.0f, 0.0f)));
    CHECK(plain.friction == static_cast<float>(DefaultPhysicalMaterialFriction));
    CHECK(plain.restitution == static_cast<float>(DefaultPhysicalMaterialRestitution));
    CHECK(plain.surface == 0);
    CHECK(simple.IsEmpty());
    CHECK(complex.valid && NearVec(complex.position, Vec3(ComplexBoxX, 0.0f, 0.0f)));

    TraceRow inside;
    inside.start = Vec3(0.0f, 0.0f, InsideZ);
    inside.end = Vec3(0.0f, 0.0f, TraceBottom);
    const TraceOut started = harness.Sync(inside);
    CHECK(started.valid && started.inside);
    CHECK(NearVec(started.position, inside.start));
    CHECK(started.friction == static_cast<float>(FloorFriction));
}

// 질의 인자(가짜 장면): 채널 filter, 태그 PlumeCollision·Plume, TraceComplex 그대로, 시작 겹침 끔·
// 면 번호 끔·재질 켬·touch 무시, World 좌표 끝점. 장면 hit 값이 출력에 그대로 간다(마찰·반발은
// float, 표면 번호는 int).
TEST(EnginePlumeCollisionQueryPort_SyncParams) {
    world_physics_test::NullPhysicsScene scene;
    scene.scriptedHit = true;
    scene.hitToReturn.blockingHit = true;
    scene.hitToReturn.startPenetrating = true;
    scene.hitToReturn.impactPoint = Vec3d(ScriptedX, ScriptedY, ScriptedZ);
    scene.hitToReturn.impactNormal = Vec3d(0.0, 1.0, 0.0);
    scene.hitToReturn.friction = ScriptedFriction;
    scene.hitToReturn.restitution = ScriptedRestitution;
    scene.hitToReturn.surfaceType = ScriptedSurface;
    CollisionWorldRig rig(&scene);
    REQUIRE(rig.started);
    PlumeSystemInstance* instance = rig.AddEffectAt(Vec3d::Zero());
    REQUIRE(instance != nullptr);
    SystemAllocator allocator;
    const CollisionQueryPortRuntime runtime(allocator);
    CollisionQueryHarness harness(runtime, instance);
    REQUIRE(harness.initialized);

    TraceRow row = Down(5.0f, 6.0f);
    row.channel = static_cast<int32>(CollisionChannel::Camera);
    row.complex = true;
    const TraceOut out = harness.Sync(row);
    REQUIRE(scene.traceCalls == 1);
    CHECK(scene.lastStart == Vec3d(5.0, 6.0, TraceTop));
    CHECK(scene.lastEnd == Vec3d(5.0, 6.0, TraceBottom));
    CHECK(scene.lastFilter.kind == QueryFilter::Kind::Channel);
    CHECK(scene.lastFilter.channel == CollisionChannel::Camera);
    CHECK(scene.lastParams.traceTag == names::TraceTag);
    CHECK(scene.lastParams.ownerTag == names::OwnerTag);
    CHECK(scene.lastParams.traceComplex);
    CHECK(!scene.lastParams.findInitialOverlaps);
    CHECK(!scene.lastParams.returnFaceIndex);
    CHECK(scene.lastParams.returnPhysicalMaterial);
    CHECK(scene.lastParams.ignoreTouches);
    CHECK(!scene.lastParams.ignoreBlocks);
    CHECK(scene.lastParams.ignoreActors.IsEmpty() && scene.lastParams.ignoreComponents.IsEmpty());
    CHECK(out.valid && out.inside);
    CHECK(out.position == Vec3(ScriptedX, ScriptedY, ScriptedZ));
    CHECK(out.normal == Vec3(0.0f, 1.0f, 0.0f));
    CHECK(out.friction == static_cast<float>(ScriptedFriction));
    CHECK(out.restitution == static_cast<float>(ScriptedRestitution));
    CHECK(out.surface == ScriptedSurface);

    row.complex = false;
    (void)harness.Sync(row);
    CHECK(scene.traceCalls == 2 && !scene.lastParams.traceComplex);
}

// hit 없음(출력 모두 0): SkipTrace, 막지 않는 채널, CVar 0, 길이 0, 바닥 밖, World 없는 인스턴스.
// 비유한 위치·범위 밖 채널은 질의하지 않고 경고가 실행 객체마다 종류마다 한 번이다(두 행·두
// 호출·새 인스턴스 데이터에도 한 번, 새 실행 객체는 다시 한 번).
TEST(EnginePlumeCollisionQueryPort_SyncMiss) {
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    CollisionVariables variables;
    CollisionWorldRig rig;
    REQUIRE(rig.started);
    REQUIRE(SpawnBoxes(rig));
    PlumeSystemInstance* instance = rig.AddEffectAt(Vec3d::Zero());
    REQUIRE(instance != nullptr);
    SystemAllocator allocator;
    {
        const CollisionQueryPortRuntime runtime(allocator);
        CollisionQueryHarness harness(runtime, instance);
        REQUIRE(harness.initialized);
        REQUIRE(harness.Sync(Down(0.0f)).valid);

        TraceRow skipped = Down(0.0f);
        skipped.skip = true;
        TraceRow ignored = Down(0.0f);
        ignored.channel = static_cast<int32>(CollisionChannel::Camera);
        TraceRow empty;
        empty.start = Vec3(0.0f, 0.0f, InsideZ);
        empty.end = empty.start;
        const TraceRow misses[] = {skipped, ignored, empty, Down(OutsideX)};
        const PortVmResult result = harness.Run(false, misses);
        REQUIRE(result.ran);
        for (int32 row = 0; row < 4; ++row) {
            CHECK(ReadOut(result, row, false).IsEmpty());
        }

        REQUIRE(variables.SetEnabled(false));
        CHECK(harness.Sync(Down(0.0f)).IsEmpty());
        REQUIRE(variables.SetEnabled(true));
        CHECK(harness.Sync(Down(0.0f)).valid);

        TraceRow notNumber = Down(0.0f);
        notNumber.start.x = engine_plume_port_vm_test::BitsFloat(NaNBits);
        TraceRow infinite = Down(0.0f);
        infinite.end.z = engine_plume_port_vm_test::BitsFloat(NegativeInfinityBits);
        TraceRow high = Down(0.0f);
        high.channel = TooHighChannel;
        TraceRow negative = Down(0.0f);
        negative.channel = NegativeChannel;
        const TraceRow bad[] = {notNumber, infinite, high, negative, Down(0.0f)};
        const PortVmResult checked = harness.Run(false, bad);
        REQUIRE(checked.ran);
        for (int32 row = 0; row < 4; ++row) {
            CHECK(ReadOut(checked, row, false).IsEmpty());
        }

        CHECK(ReadOut(checked, 4, false).valid);
        CHECK(logs.Count(NonFiniteWarning) == 1);
        CHECK(logs.Count(ChannelWarning) == 1);
        CHECK(harness.Run(false, bad).ran);
        harness.Destroy();
        harness.Init();
        REQUIRE(harness.initialized);
        CHECK(harness.Run(false, bad).ran);
        CHECK(logs.Count(NonFiniteWarning) == 1);
        CHECK(logs.Count(ChannelWarning) == 1);
    }

    const CollisionQueryPortRuntime renewed(allocator);
    CollisionQueryHarness again(renewed, instance);
    REQUIRE(again.initialized);
    TraceRow notNumber = Down(0.0f);
    notNumber.end.y = engine_plume_port_vm_test::BitsFloat(NaNBits);
    CHECK(again.Sync(notNumber).IsEmpty());
    CHECK(logs.Count(NonFiniteWarning) == 2);
    CHECK(logs.Count(ChannelWarning) == 1);

    // World 없는 인스턴스(묶음만 — 소유자가 PlumeWorldSubsystem이 아니다)는 hit 없음이고 경고가
    // 없다.
    auto batch = PlumeSystemBatch::Create(rig.data->settings);
    REQUIRE(batch);
    RandomStream stream(plume_hand_test::SystemSeed, PlumeHostRandomStream);
    auto added = batch.Value()->AddInstance(PlumeInstanceSimSettings{}, stream);
    REQUIRE(added);
    {
        CollisionQueryHarness lonely(renewed, added.Value());
        REQUIRE(lonely.initialized);
        CHECK(lonely.Sync(Down(0.0f)).IsEmpty());
        TraceRow queued = Down(0.0f);
        CHECK(lonely.Async(queued).next == 1);
        CHECK(!lonely.PostTick());
        lonely.FrameEnd();
        queued.previous = 1;
        CHECK(lonely.Async(queued).IsEmpty());
    }

    CHECK(batch.Value()->RemoveInstance(added.Value()));
    CHECK(logs.Count(TraceFailedWarning) == 0);
}

// 스레드 검사: 동기 함수를 만든 스레드가 아닌 곳에서 부르면 VM 오류 WrongContext이고 질의하지
// 않는다. 비동기 함수는 World를 읽지 않으므로 다른 스레드에서도 쌓는다.
TEST(EnginePlumeCollisionQueryPort_SyncThread) {
    world_physics_test::NullPhysicsScene scene;
    CollisionWorldRig rig(&scene);
    REQUIRE(rig.started);
    PlumeSystemInstance* instance = rig.AddEffectAt(Vec3d::Zero());
    REQUIRE(instance != nullptr);
    SystemAllocator allocator;
    const CollisionQueryPortRuntime runtime(allocator);
    CHECK(runtime.OnOwnerThread());
    CollisionQueryHarness harness(runtime, instance);
    REQUIRE(harness.initialized);
    (void)harness.Sync(Down(0.0f));
    REQUIRE(scene.traceCalls == 1);

    const PortVmResult sync = RunOnOtherThread(harness, Down(0.0f), false);
    CHECK(!sync.ran);
    CHECK(sync.error == ErrorCode::WrongContext);
    CHECK(scene.traceCalls == 1);
    const PortVmResult async = RunOnOtherThread(harness, Down(0.0f), true);
    REQUIRE(async.ran);
    CHECK(ReadOut(async, 0, true).next == 1);
    CHECK(harness.State().queued.Size() == 1);
    CHECK(scene.traceCalls == 1);
}

// 실패: 쌓기 할당 실패는 VM OutOfMemory(그 실행이 끝난다), 결과 맞추기 실패는 결과를 비우고 경고
// 한 번(모든 번호 무효), 질의 실패(TryLineTraceFirst 오류)는 hit 없음과 경고 한 번이다(동기·
// 비동기 같은 길).
TEST(EnginePlumeCollisionQueryPort_Faults) {
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    world_physics_test::NullPhysicsScene scene;
    scene.scriptedHit = true;
    scene.hitToReturn.blockingHit = true;
    CollisionWorldRig rig(&scene);
    REQUIRE(rig.started);
    PlumeSystemInstance* instance = rig.AddEffectAt(Vec3d::Zero());
    REQUIRE(instance != nullptr);
    SystemAllocator system;
    DebugDrawSwitchAllocator allocator(system);
    const CollisionQueryPortRuntime runtime(allocator);
    {
        CollisionQueryHarness harness(runtime, instance);
        REQUIRE(harness.initialized);
        allocator.failing = true;
        const TraceRow row = Down(0.0f);
        const PortVmResult failed = harness.Run(true, Span<const TraceRow>(&row, 1));
        CHECK(!failed.ran);
        CHECK(failed.error == ErrorCode::OutOfMemory);
        CHECK(harness.State().queued.IsEmpty());
        allocator.failing = false;
    }

    {
        CollisionQueryHarness harness(runtime, instance);
        REQUIRE(harness.initialized);
        const TraceRow rows[] = {Down(0.0f), Down(1.0f)};
        const PortVmResult queued = harness.Run(true, rows);
        REQUIRE(queued.ran);
        CHECK(ReadOut(queued, 1, true).next == 2);
        CHECK(!harness.PostTick());
        allocator.failing = true;
        harness.FrameEnd();
        allocator.failing = false;
        CHECK(harness.State().results.IsEmpty());
        CHECK(harness.State().pending.IsEmpty());
        CHECK(!harness.State().hasPending);
        CHECK(scene.traceCalls == 0);
        CHECK(logs.Count(DroppedWarning) == 1);
        TraceRow read = Down(0.0f);
        read.previous = 1;
        CHECK(!harness.Tick());
        CHECK(harness.Async(read).IsEmpty());
        CHECK(!harness.PostTick());
        allocator.failing = true;
        harness.FrameEnd();
        allocator.failing = false;
        CHECK(logs.Count(DroppedWarning) == 1);
    }

    {
        CollisionQueryHarness harness(runtime, instance);
        REQUIRE(harness.initialized);
        scene.traceFailure = ErrorCode::OutOfMemory;
        CHECK(harness.Sync(Down(0.0f)).IsEmpty());
        CHECK(harness.Sync(Down(0.0f)).IsEmpty());
        CHECK(logs.Count(TraceFailedWarning) == 1);
        TraceRow row = Down(0.0f);
        CHECK(harness.Async(row).next == 1);
        CHECK(!harness.PostTick());
        harness.FrameEnd();
        REQUIRE(harness.State().results.Size() == 1);
        CHECK(!harness.State().results[0].hit);
        row.previous = 1;
        CHECK(harness.Async(row).IsEmpty());
        CHECK(logs.Count(TraceFailedWarning) == 1);
        scene.traceFailure = ErrorCode::None;
        CHECK(harness.Sync(Down(0.0f)).valid);
    }
}

} // namespace engine_plume_collision_query_port_tests_file
