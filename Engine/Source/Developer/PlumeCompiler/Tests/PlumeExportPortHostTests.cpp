#include "PlumePortRuntimeRig.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Core/Math/RandomStream.h>
#include <Object/AssetId.h>
#include <Object/ObjectRefs.h>
#include <Object/ObjectRegistry.h>
#include <Plume/ExportPort.h>
#include <Plume/ExportPort.generated.h>
#include <Plume/PlumeBatchTickArgs.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeInstanceSimSettings.h>
#include <Plume/PlumeModule.h>
#include <Plume/PlumeObjectSpace.h>
#include <Plume/PlumePortCallContext.h>
#include <Plume/PlumePortDeferredCall.h>
#include <Plume/PlumePortDeferredCalls.h>
#include <Plume/PlumePortRuntimeSource.h>
#include <Plume/PlumeSimSeeds.h>
#include <Plume/PlumeSimUserParameter.h>
#include <Plume/PlumeSystemBatch.h>
#include <Plume/PlumeSystemSimSettings.h>
#include <Plume/PlumeTypeId.h>
#include <Plume/PlumeTypeRegistry.h>
#include <PlumeTestFixtures/PlumeFixtureExportHandler.h>
#include <PlumeTestFixtures/PlumeFixtureExportHandler.generated.h>
#include <PlumeTestFixtures/PlumeFixturePorts.h>
#include <TestSupport/Test.h>

// PU8f4 Export 포트 호스트 실행 시험이다(Docs/Design/Plume/09-DataPorts/09.15-Pu8f4ExportPort.ko.md
// 9.15.11절): 입자 생성이 ExportParticleData를 부르고, 뒤 tick이 모은 입자를 호스트 보관함에 미룬
// 호출로 넣는다. 시험이 World 대신 보관함을 꺼내 부른다(Take → 넣은 차례). handler
// 없음·바꿈·사라짐, 인스턴스 둘의 차례, 시스템 자산 인자를 본다.
namespace plume_export_port_host_tests_file {

using namespace rocks;
using namespace rocks::plume_compiler_test;
using namespace rocks::plume_compiler_test::port_runtime_test;

namespace {

constexpr StringView ExportType = "ExportPort";
constexpr StringView ExportMember = "Export interface";
constexpr StringView UserExport = "User.EX";
constexpr StringView UserHandler = "User.H";
// VM bool 참이다(핀 값 — 참 -1, 거짓 0).
constexpr int32 PinTrue = -1;
constexpr float ExportPosition[] = {1.0f, 2.0f, 3.0f};
constexpr float ExportSize = 4.0f;
constexpr float ExportVelocity[] = {5.0f, 6.0f, 7.0f};
constexpr uint64 SystemAssetHigh = 0x5E57;
constexpr uint64 FirstAssetLow = 1;
constexpr uint64 SecondAssetLow = 2;
constexpr int32 HostFrames = 3;
constexpr usize UserValueCount = 1;
// 시험 handler는 World 객체로 넣는다(전달이 World Registry로 푼다 — PUD314).
constexpr PlumeObjectSpace World = PlumeObjectSpace::World;
constexpr StringView AssetHandlerTemplate =
    "Plume export port {System}: {Name} holds an asset object; the callback handler must be a "
    "World object";
constexpr StringView GoneTemplate =
    "Plume export port: the callback handler is gone; {Count} particles dropped";
constexpr StringView NoSystemTemplate =
    "Plume export port: the effect has no system asset; {Count} particles dropped";
constexpr StringView NotHandlerTemplate =
    "Plume export port: {Class} does not implement IPlumeParticleCallbackHandler; particle data "
    "dropped";

PlumeTypeId ExportTypeId() noexcept {
    auto found = PlumeTypeRegistry::Find(ExportType);
    Need(static_cast<bool>(found), "ExportPort is not registered");
    return found.Value();
}

AssetId SystemAsset(uint64 low) noexcept {
    return AssetId{Guid{SystemAssetHigh, low}};
}

// 시험 Registry의 Export 포트 객체 하나와 그 실행 객체다(User.H를 handler 매개변수로 읽는다).
struct ExportObject {
    RootRef<ExportPort> root;
    UniquePtr<PlumePortRuntime> runtime;
};

ExportObject MakeExport(PortScriptEnv& env) noexcept {
    ObjectRegistry& registry = env.objects;
    const ObjectAccessContext access = registry.OwnerAccess();
    auto made = registry.NewObject<ExportPort>(access, TypeIdOf<ExportPort>());
    Need(static_cast<bool>(made), "export port object failed");
    ExportObject object;
    object.root = Move(made.Value());
    auto writable = registry.ResolveForWrite<ExportPort>(access, object.root.Handle());
    Need(static_cast<bool>(writable), "export port write failed");
    auto pointer = writable.Value().Get();
    Need(static_cast<bool>(pointer), "export port pointer failed");
    pointer.Value()->callbackHandlerParameter.name = env.Intern(UserHandler);
    PlumePortRuntimeSource source;
    source.registry = &registry;
    source.access = &access;
    auto runtime = pointer.Value()->MakeRuntime(source);
    Need(static_cast<bool>(runtime), "export port runtime failed");
    object.runtime = Move(runtime.Value());
    return object;
}

void DiscardObject(PortScriptEnv& env, ObjectHandle handle) noexcept {
    ObjectRegistry& registry = env.objects;
    CHECK(static_cast<bool>(registry.Discard(registry.OwnerAccess(), handle)));
}

RootRef<PlumeFixtureExportHandler> MakeHandler(PortScriptEnv& env) noexcept {
    ObjectRegistry& registry = env.objects;
    auto made = registry.NewObject<PlumeFixtureExportHandler>(
        registry.OwnerAccess(), TypeIdOf<PlumeFixtureExportHandler>());
    Need(static_cast<bool>(made), "export handler object failed");
    return Move(made.Value());
}

// handler가 받은 기록의 사본이다(Borrow를 시험 단언 동안 쥐지 않는다).
struct HandlerRecord {
    int32 calls = 0;
    usize total = 0;
    usize counts[PlumeFixtureExportLogCapacity] = {};
    PlumeBasicParticleData first[PlumeFixtureExportLogCapacity] = {};
    AssetId lastSystem;
    Vec3d lastOffset = Vec3d::Zero();
};

HandlerRecord Record(PortScriptEnv& env, ObjectHandle handle) noexcept {
    ObjectRegistry& registry = env.objects;
    auto writable =
        registry.ResolveForWrite<PlumeFixtureExportHandler>(registry.OwnerAccess(), handle);
    Need(static_cast<bool>(writable), "export handler read failed");
    auto pointer = writable.Value().Get();
    Need(static_cast<bool>(pointer), "export handler pointer failed");
    const PlumeFixtureExportHandler& handler = *pointer.Value();
    HandlerRecord record;
    record.calls = handler.calls;
    record.total = handler.total;
    for (usize index = 0; index < PlumeFixtureExportLogCapacity; ++index) {
        record.counts[index] = handler.counts[index];
        record.first[index] = handler.first[index];
    }

    record.lastSystem = handler.lastSystem;
    record.lastOffset = handler.lastOffset;
    return record;
}

// 보관함을 꺼내 넣은 차례로 부른다(World DeliverDeferredCalls 대신). 부른 수다.
usize Deliver(PortScriptEnv& env, PlumeSimulationHost& host) noexcept {
    PlumePortDeferredCalls& calls = host.DeferredCalls();
    Array<PlumePortDeferredCall> taken = calls.Take();
    const PlumePortCallContext context{.objects = &env.objects, .calls = &calls};
    for (PlumePortDeferredCall& entry : taken) {
        entry.call(context);
    }

    return taken.Size();
}

// 입자 첫 기록이 상수 입력(Position·Size·Velocity)인가.
bool SameParticle(const PlumeBasicParticleData& particle) noexcept {
    return particle.position == Vec3d(ExportPosition[0], ExportPosition[1], ExportPosition[2]) &&
           particle.size == ExportSize &&
           particle.velocity == Vec3d(ExportVelocity[0], ExportVelocity[1], ExportVelocity[2]);
}

// 이미터 A 하나(프레임마다 RuntimeSpawnCount개 생성)와 시스템 그래프다. 입자 생성이
// get{User.EX} → ExportParticleData(Store Data 참, 상수 Position·Size·Velocity)를 부른다.
struct ExportScene {
    explicit ExportScene(PortScriptEnv& environment) noexcept
        : env(environment), emitter(environment), doc(environment) {
        emitter.Pass(emitter.emitterSpawn);
        particleSpawn = RuntimeFront{emitter.map, "Output"};
        const Guid spawnMap = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        spawn = doc.Output(PlumeScriptRole::SystemSpawn);
        const Guid state = doc.MapSet({{"System.ExecutionState", PlumeExecutionStateTypeName}});
        doc.SetValue(state, "System.ExecutionState", IntBytes({RuntimeStateActive}));
        doc.Connect(spawnMap, "Output", state, "Source");
        spawnFront = RuntimeFront{state, "Dest"};
        const Guid updateMap = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        update = doc.Output(PlumeScriptRole::SystemUpdate);
        updateFront = RuntimeFront{updateMap, "Output"};
        const Guid get = emitter.doc.MapGet({{UserExport, ExportType}});
        emitter.doc.Connect(emitter.map, "Output", get, "Source");
        const Guid call = PortCall(emitter.doc, ExportTypeId(), "ExportParticleData");
        emitter.doc.Connect(get, UserExport, call, ExportMember);
        emitter.doc.Connect(particleSpawn.node, particleSpawn.pin, call, "Source");
        emitter.doc.SetValue(call, "Store Data", IntBytes({PinTrue}));
        emitter.doc.SetValue(call, "Position",
                             FloatBytes({ExportPosition[0], ExportPosition[1], ExportPosition[2]}));
        emitter.doc.SetValue(call, "Size", FloatBytes({ExportSize}));
        emitter.doc.SetValue(call, "Velocity",
                             FloatBytes({ExportVelocity[0], ExportVelocity[1], ExportVelocity[2]}));
        particleSpawn = RuntimeFront{call, "Dest"};
    }

    PlumeCompiledSystem Compile(Span<const PlumeUserParameterDecl> users) noexcept {
        const Guid info = emitter.doc.MapSet({{"Emitter.Info", PlumeSpawnInfoTypeName}});
        emitter.doc.SetValue(info, "Emitter.Info", SpawnInfoBytes(RuntimeSpawnCount));
        emitter.doc.Connect(emitter.map, "Output", info, "Source");
        emitter.doc.Connect(info, "Dest", emitter.emitterUpdate, "Source");
        emitter.doc.Connect(particleSpawn.node, particleSpawn.pin, emitter.particleSpawn, "Source");
        emitter.doc.Connect(emitter.map, "Output", emitter.particleUpdate, "Source");
        StageChain(doc, spawnFront.node, spawnFront.pin,
                   {StageEmitterRef(doc, StageEmitterId(0), PlumeScriptRole::EmitterSpawn)}, spawn);
        StageChain(doc, updateFront.node, updateFront.pin,
                   {StageEmitterRef(doc, StageEmitterId(0), PlumeScriptRole::EmitterUpdate)},
                   update);
        doc.Canonicalize();
        const PlumeSystemCompileEmitter emitters[] = {emitter.Entry(0, SystemEmitterA)};
        PlumeSystemCompileRequest request{doc.document, env.registry};
        request.spawnOutput = spawn;
        request.updateOutput = update;
        request.emitters = Span<const PlumeSystemCompileEmitter>(emitters, 1);
        request.userParameters = users;
        auto compiled = CompilePlumeSystem(request);
        Need(static_cast<bool>(compiled) && compiled.Value().succeeded,
             "export port host compile failed");
        return Move(compiled.Value());
    }

    PortScriptEnv& env;
    SystemEmitterDoc emitter;
    ScriptDoc doc;
    Guid spawn;
    Guid update;
    RuntimeFront spawnFront;
    RuntimeFront updateFront;
    RuntimeFront particleSpawn;
};

// User 선언 둘(User.EX 포트, User.H 객체)이다.
struct ExportDecls {
    explicit ExportDecls(PortScriptEnv& env) noexcept
        : decls{{env.Intern(UserExport), ExportTypeId()},
                {env.Intern(UserHandler), PlumeTypes::Object}} {
    }

    Span<const PlumeUserParameterDecl> View() const noexcept {
        return Span<const PlumeUserParameterDecl>(decls, 2);
    }

    PlumeUserParameterDecl decls[2];
};

// 컴파일 → 쓰기 → 읽기 결과와 호스트다(실행 객체는 이 값보다 먼저 만든다 — 묶음보다 오래 산다).
struct ExportRun {
    ExportRun(PortScriptEnv& env, ExportScene& scene, const ExportDecls& decls,
              Optional<float> fixedTick = Optional<float>()) noexcept
        : bytes(env.allocator), host(RuntimeRun::HostSettings({})), fixed(fixedTick) {
        const PlumeCompiledSystem compiled = scene.Compile(decls.View());
        Need(static_cast<bool>(WritePlumeCompiledSystemData(compiled, bytes)),
             "export port host write failed");
        Need(static_cast<bool>(ReadPlumeCompiledSystemData(bytes.View(), data)),
             "export port host read failed");
        Need(data.portSources.Size() <= RuntimeMaxSources, "export port host has too many sources");
        table.count = data.portSources.Size();
        users[0] = {UserHandler, PlumeTypes::Object, {}, {}};
        auto added = host.AddSystem(Settings(nullptr));
        Need(static_cast<bool>(added), "export port host batch failed");
        batch = added.Value();
    }

    // 묶음 설정이다(calls는 호스트 없는 묶음의 보관함 — 호스트 AddSystem은 거절한다).
    PlumeSystemSimSettings Settings(PlumePortDeferredCalls* calls) noexcept {
        PlumeSystemSimSettings settings;
        settings.compiled = &data;
        settings.randomSeed = RuntimeSystemSeed;
        settings.emitters = Span<const PlumeEmitterSimSettings>(&emitterSettings, 1);
        settings.ports = table.View();
        settings.userParameters = Span<const PlumeSimUserParameter>(users, UserValueCount);
        settings.fixedTick = fixed;
        settings.deferredCalls = calls;
        return settings;
    }

    // 인스턴스 설정이다. handler가 빈 handle이 아니면 User.H 처음 값(World)이고, warmupTicks >
    // 0이면 RuntimeDelta로 warmup한다.
    PlumeInstanceSimSettings InstanceSettings(const PlumePortRuntime*& port, AssetId system,
                                              ObjectHandle handler, int32 warmupTicks) noexcept {
        initial[0] = {UserHandler, PlumeTypes::Object, {}, handler, PlumeObjectSpace::World};
        PlumeInstanceSimSettings settings;
        settings.userPorts = Span<const PlumePortRuntime* const>(&port, 1);
        settings.systemAsset = system;
        if (!handler.IsNull()) {
            settings.userValues = Span<const PlumeSimUserParameter>(initial, UserValueCount);
        }

        if (warmupTicks > 0) {
            settings.warmupTickCount = warmupTicks;
            settings.warmupTickDelta = RuntimeDelta;
        }

        return settings;
    }

    PlumeSystemInstance* Add(const PlumePortRuntime* port, AssetId system,
                             ObjectHandle handler = ObjectHandle{},
                             int32 warmupTicks = 0) noexcept {
        auto added = batch->AddInstance(InstanceSettings(port, system, handler, warmupTicks));
        Need(static_cast<bool>(added), "export port host AddInstance failed");
        return added.Value();
    }

    void Tick() noexcept {
        Need(static_cast<bool>(host.Tick(RuntimeDelta)), "export port host tick failed");
    }

    Array<uint8> bytes;
    PlumeCompiledSystemData data;
    PlumeEmitterSimSettings emitterSettings;
    RuntimeTable table;
    PlumeSimUserParameter users[UserValueCount];
    PlumeSimUserParameter initial[UserValueCount];
    PlumeSimulationHost host;
    Optional<float> fixed;
    PlumeSystemBatch* batch = nullptr;
};

} // namespace

TEST(PlumeExportPort_HostDelivery) {
    PortScriptEnv env;
    REQUIRE(RegisterPlumeTypes(env.modules).IsOk());
    REQUIRE(RegisterPlumeTestFixturesTypes(env.modules).IsOk());
    ExportObject port = MakeExport(env);
    RootRef<PlumeFixtureExportHandler> handler = MakeHandler(env);
    {
        ExportScene scene(env);
        const ExportDecls decls(env);
        ExportRun run(env, scene, decls);
        PlumeSystemInstance* instance = run.Add(port.runtime.Get(), SystemAsset(FirstAssetLow));
        REQUIRE(instance->Users().SetObject(UserHandler, handler.Handle(), World).IsOk());
        for (int32 frame = 1; frame <= HostFrames; ++frame) {
            run.Tick();
            // 뒤 tick이 모은 입자를 호출 하나로 미룬다(전달은 무리 tick 밖 — 아직 부르지 않았다).
            CHECK(run.host.DeferredCalls().Count() == 1);
            CHECK(Record(env, handler.Handle()).calls == frame - 1);
            CHECK(Deliver(env, run.host) == 1);
            const HandlerRecord record = Record(env, handler.Handle());
            REQUIRE(record.calls == frame);
            const usize at = static_cast<usize>(frame - 1);
            CHECK(record.counts[at] == static_cast<usize>(RuntimeSpawnCount));
            CHECK(SameParticle(record.first[at]));
            CHECK(record.lastSystem == SystemAsset(FirstAssetLow));
            CHECK(record.lastOffset == Vec3d::Zero());
        }

        // 꺼내지 않은 호출은 넣은 차례로 쌓인다.
        run.Tick();
        run.Tick();
        CHECK(run.host.DeferredCalls().Count() == 2);
        CHECK(Deliver(env, run.host) == 2);
        const HandlerRecord record = Record(env, handler.Handle());
        CHECK(record.calls == HostFrames + 2);
        CHECK(record.total == static_cast<usize>((HostFrames + 2) * RuntimeSpawnCount));
    }

    DiscardObject(env, handler.Handle());
    handler.Reset();
    DiscardObject(env, port.root.Handle());
    port.root.Reset();
}

TEST(PlumeExportPort_HostHandlerChange) {
    PortScriptEnv env;
    REQUIRE(RegisterPlumeTypes(env.modules).IsOk());
    REQUIRE(RegisterPlumeTestFixturesTypes(env.modules).IsOk());
    ExportObject port = MakeExport(env);
    RootRef<PlumeFixtureExportHandler> firstHandler = MakeHandler(env);
    RootRef<PlumeFixtureExportHandler> secondHandler = MakeHandler(env);
    {
        ExportScene scene(env);
        const ExportDecls decls(env);
        ExportRun run(env, scene, decls);
        PlumeSystemInstance* first = run.Add(port.runtime.Get(), SystemAsset(FirstAssetLow));
        PlumeSystemInstance* second = run.Add(port.runtime.Get(), SystemAsset(SecondAssetLow));
        // handler가 없으면 모으지 않는다(호출이 없다).
        run.Tick();
        CHECK(run.host.DeferredCalls().Count() == 0);
        // 뒤 프레임에 정한 handler를 읽는다(앞 tick이 User 값을 다시 읽는다 — 9.15.4절).
        REQUIRE(first->Users().SetObject(UserHandler, firstHandler.Handle(), World).IsOk());
        REQUIRE(second->Users().SetObject(UserHandler, secondHandler.Handle(), World).IsOk());
        run.Tick();
        CHECK(Deliver(env, run.host) == 2);
        CHECK(Record(env, firstHandler.Handle()).calls == 1);
        CHECK(Record(env, firstHandler.Handle()).lastSystem == SystemAsset(FirstAssetLow));
        CHECK(Record(env, secondHandler.Handle()).calls == 1);
        CHECK(Record(env, secondHandler.Handle()).lastSystem == SystemAsset(SecondAssetLow));
        // 둘째 인스턴스가 첫 handler로 바꾸면 첫 handler가 두 번 받는다.
        REQUIRE(second->Users().SetObject(UserHandler, firstHandler.Handle(), World).IsOk());
        run.Tick();
        CHECK(Deliver(env, run.host) == 2);
        CHECK(Record(env, firstHandler.Handle()).calls == 3);
        CHECK(Record(env, secondHandler.Handle()).calls == 1);
        // handler를 비우면 다시 모으지 않는다.
        REQUIRE(first->Users().SetObject(UserHandler, ObjectHandle{}, World).IsOk());
        REQUIRE(second->Users().SetObject(UserHandler, ObjectHandle{}, World).IsOk());
        run.Tick();
        CHECK(run.host.DeferredCalls().Count() == 0);
    }

    DiscardObject(env, firstHandler.Handle());
    firstHandler.Reset();
    DiscardObject(env, secondHandler.Handle());
    secondHandler.Reset();
    DiscardObject(env, port.root.Handle());
    port.root.Reset();
}

TEST(PlumeExportPort_HostHandlerGone) {
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    PortScriptEnv env;
    REQUIRE(RegisterPlumeTypes(env.modules).IsOk());
    REQUIRE(RegisterPlumeTestFixturesTypes(env.modules).IsOk());
    ExportObject port = MakeExport(env);
    RootRef<PlumeFixtureExportHandler> handler = MakeHandler(env);
    RootRef<PlumeFixtureExportHandler> kept = MakeHandler(env);
    {
        ExportScene scene(env);
        const ExportDecls decls(env);
        ExportRun run(env, scene, decls);
        PlumeSystemInstance* gone = run.Add(port.runtime.Get(), SystemAsset(FirstAssetLow));
        PlumeSystemInstance* stays = run.Add(port.runtime.Get(), SystemAsset(SecondAssetLow));
        REQUIRE(gone->Users().SetObject(UserHandler, handler.Handle(), World).IsOk());
        REQUIRE(stays->Users().SetObject(UserHandler, kept.Handle(), World).IsOk());
        run.Tick();
        CHECK(run.host.DeferredCalls().Count() == 2);
        // 전달 전에 handler가 사라지면 그 호출은 경고 뒤 건너뛰고 다음 호출은 그대로 간다.
        const ObjectHandle goneHandle = handler.Handle();
        DiscardObject(env, goneHandle);
        handler.Reset();
        CHECK(Deliver(env, run.host) == 2);
        CHECK(logs.Count(LogLevel::Warning, GoneTemplate) == 1);
        CHECK(Record(env, kept.Handle()).calls == 1);
        CHECK(Record(env, kept.Handle()).counts[0] == static_cast<usize>(RuntimeSpawnCount));
        // 지워진 handler를 가리킨 채 효과가 계속 돌아도 경고는 handler마다 한 번이다.
        run.Tick();
        CHECK(Deliver(env, run.host) == 2);
        CHECK(logs.Count(LogLevel::Warning, GoneTemplate) == 1);
        CHECK(Record(env, kept.Handle()).calls == 2);
    }

    DiscardObject(env, kept.Handle());
    kept.Reset();
    DiscardObject(env, port.root.Handle());
    port.root.Reset();
}

TEST(PlumeExportPort_HostWrongHandler) {
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    PortScriptEnv env;
    REQUIRE(RegisterPlumeTypes(env.modules).IsOk());
    REQUIRE(RegisterPlumeTestFixturesTypes(env.modules).IsOk());
    ExportObject port = MakeExport(env);
    RootRef<PlumeFixtureExportHandler> handler = MakeHandler(env);
    {
        ExportScene scene(env);
        const ExportDecls decls(env);
        ExportRun run(env, scene, decls);
        // interface가 없는 객체(포트 객체 자신)는 handler마다 경고 한 번 뒤 버린다(PUD307).
        PlumeSystemInstance* wrong = run.Add(port.runtime.Get(), SystemAsset(FirstAssetLow));
        REQUIRE(wrong->Users().SetObject(UserHandler, port.root.Handle(), World).IsOk());
        // 시스템 자산이 없는 효과는 호출마다 경고 뒤 버린다(UE Invalid system handle).
        PlumeSystemInstance* noSystem = run.Add(port.runtime.Get(), AssetId{});
        REQUIRE(noSystem->Users().SetObject(UserHandler, handler.Handle(), World).IsOk());
        for (int32 frame = 1; frame <= HostFrames; ++frame) {
            run.Tick();
            CHECK(Deliver(env, run.host) == 2);
        }

        CHECK(logs.Count(LogLevel::Warning, NotHandlerTemplate) == 1);
        CHECK(logs.Count(LogLevel::Warning, NoSystemTemplate) == static_cast<uint32>(HostFrames));
        CHECK(Record(env, handler.Handle()).calls == 0);
    }

    DiscardObject(env, handler.Handle());
    handler.Reset();
    DiscardObject(env, port.root.Handle());
    port.root.Reset();
}

TEST(PlumeExportPort_HostAssetHandler) {
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    PortScriptEnv env;
    REQUIRE(RegisterPlumeTypes(env.modules).IsOk());
    REQUIRE(RegisterPlumeTestFixturesTypes(env.modules).IsOk());
    ExportObject port = MakeExport(env);
    RootRef<PlumeFixtureExportHandler> handler = MakeHandler(env);
    {
        ExportScene scene(env);
        const ExportDecls decls(env);
        ExportRun run(env, scene, decls);
        PlumeSystemInstance* instance = run.Add(port.runtime.Get(), SystemAsset(FirstAssetLow));
        // 에셋 공간 값은 handler가 아니다: 같은 값 동안 경고 한 번, 모으지 않는다(PUD314).
        REQUIRE(instance->Users().SetObject(UserHandler, handler.Handle()).IsOk());
        for (int32 frame = 1; frame <= HostFrames; ++frame) {
            run.Tick();
            CHECK(run.host.DeferredCalls().Count() == 0);
        }

        CHECK(logs.Count(LogLevel::Warning, AssetHandlerTemplate) == 1);
        // World 값으로 바꾸면 모으고, 다시 에셋 값이 오면 다시 경고한다.
        REQUIRE(instance->Users().SetObject(UserHandler, handler.Handle(), World).IsOk());
        run.Tick();
        CHECK(Deliver(env, run.host) == 1);
        REQUIRE(instance->Users().SetObject(UserHandler, handler.Handle()).IsOk());
        run.Tick();
        CHECK(run.host.DeferredCalls().Count() == 0);
        CHECK(logs.Count(LogLevel::Warning, AssetHandlerTemplate) == 2);
        CHECK(Record(env, handler.Handle()).calls == 1);
    }

    DiscardObject(env, handler.Handle());
    handler.Reset();
    DiscardObject(env, port.root.Handle());
    port.root.Reset();
}

// 무리 tick 밖에서 도는 시뮬레이션도 호스트 보관함에 넣는다: World 처음 값의 warmup(값이 warmup
// 앞에 들어간다), 전진(잠시 solo 묶음 — 지운 묶음의 호출이 남음), solo ManualTick, RemoveInstance
// 뒤에도 넣은 호출은 남는다(인스턴스를 가리키지 않음).
TEST(PlumeExportPort_HostDeferredPaths) {
    PortScriptEnv env;
    REQUIRE(RegisterPlumeTypes(env.modules).IsOk());
    REQUIRE(RegisterPlumeTestFixturesTypes(env.modules).IsOk());
    ExportObject port = MakeExport(env);
    RootRef<PlumeFixtureExportHandler> handler = MakeHandler(env);
    constexpr int32 AdvanceTicks = 2;
    {
        ExportScene scene(env);
        const ExportDecls decls(env);
        ExportRun run(env, scene, decls);
        PlumeSystemInstance* instance = run.Add(port.runtime.Get(), SystemAsset(FirstAssetLow),
                                                handler.Handle(), RuntimeWarmupTicks);
        CHECK(instance->Users().GetObjectSpace(UserHandler).Value() == World);
        CHECK(run.host.DeferredCalls().Count() == static_cast<usize>(RuntimeWarmupTicks));
        CHECK(Deliver(env, run.host) == static_cast<usize>(RuntimeWarmupTicks));
        CHECK(Record(env, handler.Handle()).calls == RuntimeWarmupTicks);

        REQUIRE(run.host.AdvanceSimulation(*instance, AdvanceTicks, RuntimeDelta).IsOk());
        CHECK(run.host.DeferredCalls().Count() == static_cast<usize>(AdvanceTicks));
        CHECK(Deliver(env, run.host) == static_cast<usize>(AdvanceTicks));

        REQUIRE(run.host.SetSolo(*instance, true).IsOk());
        REQUIRE(run.host.ManualTick(*instance, RuntimeDelta).IsOk());
        REQUIRE(run.host.SetSolo(*instance, false).IsOk());
        CHECK(run.host.DeferredCalls().Count() == 1);
        CHECK(Deliver(env, run.host) == 1);

        run.Tick();
        REQUIRE(run.batch->RemoveInstance(instance).IsOk());
        CHECK(run.host.DeferredCalls().Count() == 1);
        CHECK(Deliver(env, run.host) == 1);
        CHECK(Record(env, handler.Handle()).calls == RuntimeWarmupTicks + AdvanceTicks + 2);
        CHECK(Record(env, handler.Handle()).lastSystem == SystemAsset(FirstAssetLow));
    }

    DiscardObject(env, handler.Handle());
    handler.Reset();
    DiscardObject(env, port.root.Handle());
    port.root.Reset();
}

// 일시정지 인스턴스는 앞·뒤 tick이 돌지 않아 호출이 없고, 풀면 다시 넣는다.
TEST(PlumeExportPort_HostPaused) {
    PortScriptEnv env;
    REQUIRE(RegisterPlumeTypes(env.modules).IsOk());
    REQUIRE(RegisterPlumeTestFixturesTypes(env.modules).IsOk());
    ExportObject port = MakeExport(env);
    RootRef<PlumeFixtureExportHandler> handler = MakeHandler(env);
    {
        ExportScene scene(env);
        const ExportDecls decls(env);
        ExportRun run(env, scene, decls);
        PlumeSystemInstance* instance =
            run.Add(port.runtime.Get(), SystemAsset(FirstAssetLow), handler.Handle());
        run.Tick();
        CHECK(Deliver(env, run.host) == 1);
        REQUIRE(instance->SetPaused(true).IsOk());
        for (int32 frame = 0; frame < HostFrames; ++frame) {
            run.Tick();
            CHECK(run.host.DeferredCalls().Count() == 0);
        }

        REQUIRE(instance->SetPaused(false).IsOk());
        run.Tick();
        CHECK(Deliver(env, run.host) == 1);
        CHECK(Record(env, handler.Handle()).calls == 2);
    }

    DiscardObject(env, handler.Handle());
    handler.Reset();
    DiscardObject(env, port.root.Handle());
    port.root.Reset();
}

// 고정 틱 substep마다 뒤 tick이 호출 하나를 넣는다(앞 step 값이 남는다).
TEST(PlumeExportPort_HostFixedTick) {
    PortScriptEnv env;
    REQUIRE(RegisterPlumeTypes(env.modules).IsOk());
    REQUIRE(RegisterPlumeTestFixturesTypes(env.modules).IsOk());
    ExportObject port = MakeExport(env);
    RootRef<PlumeFixtureExportHandler> handler = MakeHandler(env);
    constexpr float HalfStep = RuntimeDelta / 2.0f;
    constexpr usize StepsPerTick = 2;
    {
        ExportScene scene(env);
        const ExportDecls decls(env);
        ExportRun run(env, scene, decls, Optional<float>(HalfStep));
        (void)run.Add(port.runtime.Get(), SystemAsset(FirstAssetLow), handler.Handle());
        run.Tick();
        CHECK(run.host.DeferredCalls().Count() == StepsPerTick);
        CHECK(Deliver(env, run.host) == StepsPerTick);
    }

    DiscardObject(env, handler.Handle());
    handler.Reset();
    DiscardObject(env, port.root.Handle());
    port.root.Reset();
}

// 호스트 없는 묶음: 설정 deferredCalls가 있으면 그것, 없으면 묶음 자신의 보관함이다. 호스트
// AddSystem은 deferredCalls를 거절한다. 처음 값·선언 공간 규칙(World는 object 타입 처음 값만).
TEST(PlumeExportPort_HostlessBatch) {
    PortScriptEnv env;
    REQUIRE(RegisterPlumeTypes(env.modules).IsOk());
    REQUIRE(RegisterPlumeTestFixturesTypes(env.modules).IsOk());
    ExportObject port = MakeExport(env);
    RootRef<PlumeFixtureExportHandler> handler = MakeHandler(env);
    {
        ExportScene scene(env);
        const ExportDecls decls(env);
        ExportRun run(env, scene, decls);
        PlumePortDeferredCalls external(env.allocator);
        auto rejected = run.host.AddSystem(run.Settings(&external));
        CHECK((!rejected && rejected.Error() == ErrorCode::InvalidArgument));

        PlumeBatchTickArgs args;
        args.deltaTime = args.worldDeltaTime = RuntimeDelta;
        // 인스턴스가 stream을 가리키므로 묶음보다 먼저 만든다.
        RandomStream stream(RuntimeHostSeed, PlumeHostRandomStream);
        const PlumePortRuntime* runtime = port.runtime.Get();
        {
            auto batch = PlumeSystemBatch::Create(run.Settings(&external));
            REQUIRE(static_cast<bool>(batch));
            CHECK(&batch.Value()->DeferredCalls() == &external);
            REQUIRE(static_cast<bool>(batch.Value()->AddInstance(
                run.InstanceSettings(runtime, SystemAsset(FirstAssetLow), handler.Handle(), 0),
                stream)));
            REQUIRE(batch.Value()->Tick(args).IsOk());
            CHECK(external.Count() == 1);
        }

        // 묶음이 없어져도 설정 보관함의 호출은 남는다.
        CHECK(external.Count() == 1);
        {
            auto batch = PlumeSystemBatch::Create(run.Settings(nullptr));
            REQUIRE(static_cast<bool>(batch));
            REQUIRE(static_cast<bool>(batch.Value()->AddInstance(
                run.InstanceSettings(runtime, SystemAsset(FirstAssetLow), handler.Handle(), 0),
                stream)));
            REQUIRE(batch.Value()->Tick(args).IsOk());
            CHECK(batch.Value()->DeferredCalls().Count() == 1);
            CHECK(external.Count() == 1);
            // 처음 값 World는 object 타입만이다(DataPort User.EX에 World면 InvalidArgument).
            PlumeInstanceSimSettings wrong =
                run.InstanceSettings(runtime, SystemAsset(FirstAssetLow), handler.Handle(), 0);
            const PlumeSimUserParameter portWorld[] = {
                {UserExport, ExportTypeId(), {}, {}, PlumeObjectSpace::World}};
            wrong.userValues = Span<const PlumeSimUserParameter>(portWorld);
            auto refused = batch.Value()->AddInstance(wrong, stream);
            CHECK((!refused && refused.Error() == ErrorCode::InvalidArgument));
        }

        // 선언(기본 객체)은 Asset만이다.
        run.users[0].space = PlumeObjectSpace::World;
        auto worldDefault = run.host.AddSystem(run.Settings(nullptr));
        CHECK((!worldDefault && worldDefault.Error() == ErrorCode::InvalidArgument));
        run.users[0].space = PlumeObjectSpace::Asset;
    }

    DiscardObject(env, handler.Handle());
    handler.Reset();
    DiscardObject(env, port.root.Handle());
    port.root.Reset();
}

} // namespace plume_export_port_host_tests_file
