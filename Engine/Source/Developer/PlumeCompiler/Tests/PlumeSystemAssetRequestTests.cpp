#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <PlumeTestFixtures/PlumeCompilerTestLogs.h>
#include <PlumeTestFixtures/PlumeSystemTestEnv.h>

#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Base/InitializerList.h>
#include <Platform/Memory.h>
#include <Plume/PlumeEmitter.generated.h>
#include <Plume/PlumeEmitterVersion.generated.h>
#include <Plume/PlumeModule.h>
#include <Plume/PlumeLightRendererProperties.generated.h>
#include <Plume/PlumeLightRendererProperties.h>
#include <Plume/PlumeMeshRendererProperties.generated.h>
#include <Plume/PlumeMeshRendererProperties.h>
#include <Plume/PlumeRendererProperties.generated.h>
#include <Plume/PlumeRibbonRendererProperties.generated.h>
#include <Plume/PlumeRibbonRendererProperties.h>
#include <Plume/PlumeScript.generated.h>
#include <Plume/PlumeBindingNames.h>
#include <Plume/PlumeSpriteRendererProperties.generated.h>
#include <Plume/PlumeSpriteRendererProperties.h>
#include <Plume/PlumeSystem.generated.h>
#include <PlumeCompiler/PlumeSystemAssetRequest.h>
#include <PlumeCompiler/PlumeSystemCompileKey.h>
#include <TestSupport/Test.h>

// PU4e2d 자산 → 요청 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.11-Composition.ko.md
// PU4e2d, 시험 목록 06.12.12절): 시스템 그래프 출력 노드 찾기, 이미터 노출·고른 버전,
// liveConstants의 static·즉시 상수 나눔(position double → float), 이름 겹침 Warning 로그, 쿠킹 선택
// 실효 값, 버전 없음·모르는 타입·손상 값 오류, 만든 요청으로 컴파일. PU6a 렌더러 이름 모으기
// (10.12.4절)도 본다.
namespace rocks::plume_compiler_test {

namespace {

constexpr uint64 AssetRequestPackageId = 0x9500;
constexpr float AssetRequestAccel = 3.0f;
constexpr double AssetRequestPosition[] = {1.5, -2.25, 1.0e6};
constexpr StringView AssetRequestBuiltError =
    "Plume system compile request was not built: the {What} could not be resolved ({Error})";
constexpr StringView AssetRequestDuplicateWarning =
    "Plume live constant {Name} is stored more than once; the first value is used";

constexpr uint64 AssetRequestGuidHigh = 0x504C554D45524551ull;
constexpr StringView AssetRequestUnknownTypeError =
    "Plume system compile request was not built: parameter {Name} has unknown type {Type}";
constexpr StringView AssetRequestCorruptError =
    "Plume system compile request was not built: stored value of {Name} is corrupt ({Reason})";
constexpr StringView AssetRequestNoVersionError =
    "Plume system compile request was not built: the emitter of a slot has no version {Version}";

constexpr StringView AssetRequestOutputError =
    "Plume system compile request was not built: output node {Node} properties could not be "
    "read ({Error})";
// 처리기 시험의 id 아래 값·의존 id 아래 값·수 필드다.
constexpr uint64 AssetRequestFirstHandler = 0x71;
constexpr uint64 AssetRequestSecondHandler = 0x72;
constexpr uint64 AssetRequestThirdHandler = 0x73;
constexpr uint64 AssetRequestDependency = 0x80;
constexpr int32 AssetRequestSpawnNumber = 3;
constexpr int32 AssetRequestMaxEvents = 5;
constexpr int32 AssetRequestMinSpawn = 1;
// 시뮬레이션 단계 id·묶음 반복 수다(08.32.3절).
constexpr uint64 AssetRequestFirstStage = 0x91;
constexpr uint64 AssetRequestSecondStage = 0x92;
constexpr int32 AssetRequestStageLoops = 4;
// 읽을 수 없는 property record byte다.
constexpr uint8 AssetRequestCorruptByte = 0xFF;

Guid AssetRequestGuid(uint64 value) noexcept {
    Guid guid;
    guid.high = AssetRequestGuidHigh;
    guid.low = value;
    return guid;
}

// 시스템 자산 하나(시스템·이미터·버전 둘·단계 스크립트)를 만드는 환경이다. Name 필드는 컴파일
// 등록표 pool(ScriptEnv)의 이름이다.
struct AssetRequestScene {
    AssetRequestScene() noexcept {
        ready = assets.Ready() && RegisterPlumeTypes(assets.modules).IsOk();
        if (!ready) {
            return;
        }

        ObjectRegistry& registry = Objects();
        auto made = NewPackage(registry, registry.OwnerAccess(),
                               asset_test::FixedId(AssetRequestPackageId), PackageKind::Editor);
        ready = static_cast<bool>(made);
        if (ready) {
            package = made.Value().Handle();
            packageRoot = Move(made.Value());
        }
    }

    ObjectRegistry& Objects() noexcept {
        return *assets.source;
    }

    template <class T>
    ObjectHandle NewAsset() noexcept {
        return asset_test::Make<Asset>(Objects(), TypeIdOf<T>(), package, "");
    }

    template <class T>
    ObjectHandle NewInner(ObjectHandle outer, StringView name) noexcept {
        return asset_test::Make<Object>(Objects(), TypeIdOf<T>(), outer, name);
    }

    template <class T>
    T* At(ObjectHandle handle) noexcept {
        return asset_test::Pointer<T>(Objects(), handle);
    }

    template <class Owner, class Field>
    bool SetRef(ObjectHandle owner, Field Owner::* field, ObjectHandle target) noexcept {
        return asset_test::WithBorrow<Owner>(Objects(), owner, [&](Owner& value) noexcept {
            return Objects()
                .SetReference(Objects().OwnerAccess(), owner, value.*field, target)
                .IsOk();
        });
    }

    template <class Owner, class Field>
    bool AddRef(ObjectHandle owner, Field Owner::* field, ObjectHandle target) noexcept {
        return asset_test::WithBorrow<Owner>(Objects(), owner, [&](Owner& value) noexcept {
            return Objects()
                .AddReference(Objects().OwnerAccess(), owner, value.*field, target)
                .IsOk();
        });
    }

    asset_test::AssetEnv assets;
    RootRef<Package> packageRoot;
    ObjectHandle package{};
    bool ready = false;
};

// 저장 매개변수다.
PlumeStoredParameter AssetRequestParameter(ScriptEnv& env, StringView name, StringView type,
                                           bool isStatic, Span<const uint8> value) noexcept {
    PlumeStoredParameter parameter(TestAllocator());
    parameter.name = env.Intern(name);
    parameter.type = env.Intern(type);
    parameter.isStatic = isStatic;
    Need(parameter.value.TryAppend(value).IsOk(), "parameter value failed");
    return parameter;
}

// 만든 자산의 handle들이다.
struct AssetRequestHandles {
    ObjectHandle system;
    ObjectHandle emitter;
    ObjectHandle exposed;
    ObjectHandle other;
    ObjectHandle particleUpdate;
    ObjectHandle particleSpawn;
};

// 이미터 A(노출 버전 V1 — 이미터 그래프, 다른 버전 V2)와 시스템 그래프를 가진 시스템 자산이다.
// V1의 입자 갱신 스크립트에 즉시 상수 Accel·static Flag·position Pos, 입자 생성 스크립트에 같은
// 이름 Accel(겹침)을 둔다. User.Scale은 float다.
AssetRequestHandles AssetRequestBuildAsset(AssetRequestScene& scene, ScriptEnv& env,
                                           SystemEmitterDoc& emitterDoc,
                                           SystemDoc& systemDoc) noexcept {
    AssetRequestHandles handles;
    handles.system = scene.NewAsset<PlumeSystem>();
    handles.emitter = scene.NewInner<PlumeEmitter>(handles.system, "A");
    handles.exposed = scene.NewInner<PlumeEmitterVersion>(handles.emitter, "V1");
    handles.other = scene.NewInner<PlumeEmitterVersion>(handles.emitter, "V2");
    const ObjectHandle systemSpawn = scene.NewInner<PlumeScript>(handles.system, "SystemSpawn");
    handles.particleSpawn = scene.NewInner<PlumeScript>(handles.exposed, "ParticleSpawn");
    handles.particleUpdate = scene.NewInner<PlumeScript>(handles.exposed, "ParticleUpdate");
    Need(!handles.system.IsNull() && !handles.emitter.IsNull() && !handles.exposed.IsNull() &&
             !handles.other.IsNull() && !systemSpawn.IsNull() && !handles.particleSpawn.IsNull() &&
             !handles.particleUpdate.IsNull(),
         "asset objects failed");
    Need(scene.AddRef(handles.emitter, &PlumeEmitter::versions, handles.exposed) &&
             scene.AddRef(handles.emitter, &PlumeEmitter::versions, handles.other) &&
             scene.SetRef(handles.system, &PlumeSystem::systemSpawn, systemSpawn) &&
             scene.SetRef(handles.exposed, &PlumeEmitterVersion::particleSpawn,
                          handles.particleSpawn) &&
             scene.SetRef(handles.exposed, &PlumeEmitterVersion::particleUpdate,
                          handles.particleUpdate),
         "asset references failed");

    scene.At<PlumeEmitter>(handles.emitter)->exposedVersion = AssetRequestGuid(1);
    scene.At<PlumeEmitterVersion>(handles.exposed)->version.id = AssetRequestGuid(1);
    scene.At<PlumeEmitterVersion>(handles.other)->version.id = AssetRequestGuid(2);
    PlumeEmitterVersion* version = scene.At<PlumeEmitterVersion>(handles.exposed);
    version->persistentIds = true;
    version->localSpace = true;
    Need(version->attributesToPreserve.TryPushBack(env.Intern("Particles.Age")).IsOk(),
         "preserve failed");
    emitterDoc.doc.Canonicalize();
    version->graph = Move(emitterDoc.doc.document);

    const Array<uint8> accel = FloatBytes({AssetRequestAccel});
    const Array<uint8> other = FloatBytes({AssetRequestAccel + 1.0f});
    const Array<uint8> flag = IntBytes({-1});
    uint8 position[sizeof(AssetRequestPosition)] = {};
    platform::MemoryCopy(position, AssetRequestPosition, sizeof(position));
    PlumeScript* update = scene.At<PlumeScript>(handles.particleUpdate);
    Need(update->liveConstants
                 .TryPushBack(AssetRequestParameter(env, "Constants.A.Gravity.Accel", "float",
                                                    false, accel.View()))
                 .IsOk() &&
             update->liveConstants
                 .TryPushBack(
                     AssetRequestParameter(env, "Constants.A.Flag", "bool", true, flag.View()))
                 .IsOk() &&
             update->liveConstants
                 .TryPushBack(AssetRequestParameter(env, "Constants.A.Pos", "position", false,
                                                    Span<const uint8>(position, sizeof(position))))
                 .IsOk(),
         "update constants failed");
    PlumeScript* spawn = scene.At<PlumeScript>(handles.particleSpawn);
    Need(spawn->liveConstants
             .TryPushBack(AssetRequestParameter(env, "Constants.A.Gravity.Accel", "float", false,
                                                other.View()))
             .IsOk(),
         "spawn constants failed");

    PlumeSystem* system = scene.At<PlumeSystem>(handles.system);
    const Array<uint8> scale = FloatBytes({1.0f});
    Need(system->userParameters
             .TryPushBack(AssetRequestParameter(env, "User.Scale", "float", false, scale.View()))
             .IsOk(),
         "user parameter failed");
    systemDoc.doc.Canonicalize();
    system->graph = Move(systemDoc.doc.document);
    Need(asset_test::WithBorrow<PlumeSystem>(
             scene.Objects(), handles.system,
             [&](PlumeSystem& value) noexcept {
                 auto added = scene.Objects().AddElement(scene.Objects().OwnerAccess(),
                                                         handles.system, value.emitters);
                 if (!added) {
                     return false;
                 }

                 PlumeEmitterSlot& slot = value.emitters[added.Value()];
                 slot.id = StageEmitterId(0);
                 slot.name = env.Intern(SystemEmitterA);
                 return scene.Objects()
                     .SetElementReference(scene.Objects().OwnerAccess(), handles.system,
                                          value.emitters, added.Value(), slot.emitter,
                                          handles.emitter)
                     .IsOk();
             }),
         "slot failed");
    return handles;
}

bool AssetRequestBytesAre(Span<const uint8> bytes, const Array<uint8>& expected) noexcept {
    if (bytes.Size() != expected.Size()) {
        return false;
    }

    for (usize index = 0; index < bytes.Size(); ++index) {
        if (bytes[index] != expected[index]) {
            return false;
        }
    }

    return true;
}

} // namespace

TEST(PlumeCompiler_SystemAssetRequest) {
    // 자산에서 만든 요청: 시스템·이미터 출력 노드, 노출 버전의 그래프·설정·보존 속성, User 선언,
    // static 값(bool 참 → 1)·즉시 상수(position double → float), 겹친 이름은 앞(입자 생성은 slot
    // 안 단계 순서로 갱신보다 앞)과 Warning 로그 하나. 편집 컴파일은 즉시 상수 uniform·다듬기 끔,
    // 쿠킹은 굽기·다듬기 켬. 만든 요청은 컴파일에 성공한다.
    ScriptEnv env;
    SystemEmitterDoc emitterDoc(env);
    SystemDefaultChains(emitterDoc);
    const Guid emitterOutputs[] = {emitterDoc.emitterSpawn, emitterDoc.emitterUpdate,
                                   emitterDoc.particleSpawn, emitterDoc.particleUpdate};
    SystemDoc systemDoc(env);
    const Guid systemSpawn = systemDoc.spawn;
    const Guid systemUpdate = systemDoc.update;
    AssetRequestScene scene;
    REQUIRE(scene.ready);
    const AssetRequestHandles handles = AssetRequestBuildAsset(scene, env, emitterDoc, systemDoc);

    for (const bool forCook : {false, true}) {
        PlumeCompilerTestLogs logs;
        LogInstallScope installed(logs.logs);
        PlumeSystemCompileInputs inputs(env.registry);
        REQUIRE(static_cast<bool>(
            BuildPlumeSystemCompileRequest(scene.Objects(), handles.system, forCook, inputs)));
        CHECK(logs.Count(LogLevel::Warning, AssetRequestDuplicateWarning) == 1);
        CHECK(inputs.spawnOutput == systemSpawn);
        CHECK(inputs.updateOutput == systemUpdate);
        CHECK(inputs.rapidIteration == !forCook);
        CHECK(inputs.trimAttributes == forCook);
        CHECK(!inputs.compressAttributes);
        REQUIRE(inputs.emitters.Size() == 1);
        const PlumeSystemCompileEmitter& emitter = inputs.emitters[0];
        CHECK(emitter.id == StageEmitterId(0));
        CHECK(emitter.name == SystemEmitterA);
        CHECK(emitter.enabled);
        CHECK(emitter.document == &scene.At<PlumeEmitterVersion>(handles.exposed)->graph);
        CHECK(emitter.emitterSpawnOutput == emitterOutputs[0]);
        CHECK(emitter.emitterUpdateOutput == emitterOutputs[1]);
        CHECK(emitter.particleSpawnOutput == emitterOutputs[2]);
        CHECK(emitter.particleUpdateOutput == emitterOutputs[3]);
        CHECK(emitter.persistentIds && emitter.localSpace);
        REQUIRE(emitter.attributesToPreserve.Size() == 1);
        CHECK(emitter.attributesToPreserve[0] == env.Intern("Particles.Age"));
        REQUIRE(inputs.userParameters.Size() == 1);
        CHECK(inputs.userParameters[0].name == env.Intern("User.Scale"));
        CHECK(inputs.userParameters[0].type == PlumeTypes::Float);
        REQUIRE(inputs.staticValues.Size() == 1);
        CHECK(inputs.staticValues[0].name == env.Intern("Constants.A.Flag"));
        CHECK(inputs.staticValues[0].value == 1);

        REQUIRE(inputs.rapidIterationValues.Size() == 2);
        const PlumeCompileConstant& accel = inputs.rapidIterationValues[0];
        CHECK(accel.name == "Constants.A.Gravity.Accel");
        CHECK(accel.type == PlumeTypes::Float);
        CHECK(AssetRequestBytesAre(accel.value, FloatBytes({AssetRequestAccel + 1.0f})));
        const PlumeCompileConstant& position = inputs.rapidIterationValues[1];
        CHECK(position.name == "Constants.A.Pos");
        CHECK(position.type == PlumeTypes::Position);
        CHECK(AssetRequestBytesAre(position.value,
                                   FloatBytes({static_cast<float>(AssetRequestPosition[0]),
                                               static_cast<float>(AssetRequestPosition[1]),
                                               static_cast<float>(AssetRequestPosition[2])})));

        // 옮겨도 요청이 같은 값을 가리킨다.
        PlumeSystemCompileInputs moved = Move(inputs);
        const PlumeSystemCompileRequest request = moved.Request();
        CHECK(request.emitters[0].name == SystemEmitterA);
        CHECK(request.rapidIterationValues[1].name == "Constants.A.Pos");
        auto compiled = CompilePlumeSystem(request);
        REQUIRE(static_cast<bool>(compiled));
        CHECK(compiled.Value().succeeded);
    }
}

TEST(PlumeCompiler_SystemAssetRequestCookOptions) {
    // 쿠킹 선택 실효 값(UE ShouldUseRapidIterationParameters·ShouldTrimAttributes): 편집 컴파일은
    // bakeLiveConstants·trimAttributes만, 쿠킹은 OnCook 값만 본다(서로 영향 없음). 압축은 늘
    // compressAttributes다.
    ScriptEnv env;
    SystemEmitterDoc emitterDoc(env);
    SystemDefaultChains(emitterDoc);
    SystemDoc systemDoc(env);
    AssetRequestScene scene;
    REQUIRE(scene.ready);
    const AssetRequestHandles handles = AssetRequestBuildAsset(scene, env, emitterDoc, systemDoc);
    for (const bool edit : {false, true}) {
        for (const bool onCook : {false, true}) {
            PlumeCookOptions& cook = scene.At<PlumeSystem>(handles.system)->cookOptions;
            cook.bakeLiveConstants = edit;
            cook.trimAttributes = edit;
            cook.bakeLiveConstantsOnCook = onCook;
            cook.trimAttributesOnCook = onCook;
            // 입자 읽기 무시는 편집·쿠킹 칸이 하나다(UE bIgnoreParticleReadsForAttributeTrim).
            cook.ignoreParticleReadsForTrim = onCook;
            cook.compressAttributes = edit != onCook;
            for (const bool forCook : {false, true}) {
                PlumeCompilerTestLogs logs;
                LogInstallScope installed(logs.logs);
                PlumeSystemCompileInputs inputs(env.registry);
                REQUIRE(static_cast<bool>(BuildPlumeSystemCompileRequest(
                    scene.Objects(), handles.system, forCook, inputs)));
                const bool chosen = forCook ? onCook : edit;
                CHECK(inputs.rapidIteration == !chosen);
                CHECK(inputs.trimAttributes == chosen);
                CHECK(inputs.ignoreParticleReadsForTrim == onCook);
                CHECK(inputs.compressAttributes == (edit != onCook));
                CHECK(inputs.optimize);
            }
        }
    }
}

TEST(PlumeCompiler_SystemAssetRequestVersions) {
    // slot이 고른 버전(V2)을 쓰고, 없는 버전은 NotFound와 Error 로그다. 이미터 출력 노드가 없는
    // 그래프(V2)는 빈 id다. 시스템이 아닌 handle은 NotFound다. 실패하면 out은 그대로다.
    ScriptEnv env;
    SystemEmitterDoc emitterDoc(env);
    SystemDefaultChains(emitterDoc);
    SystemDoc systemDoc(env);
    AssetRequestScene scene;
    REQUIRE(scene.ready);
    const AssetRequestHandles handles = AssetRequestBuildAsset(scene, env, emitterDoc, systemDoc);
    scene.At<PlumeSystem>(handles.system)->emitters[0].emitterVersion = AssetRequestGuid(2);
    {
        PlumeCompilerTestLogs logs;
        LogInstallScope installed(logs.logs);
        PlumeSystemCompileInputs inputs(env.registry);
        REQUIRE(static_cast<bool>(
            BuildPlumeSystemCompileRequest(scene.Objects(), handles.system, false, inputs)));
        REQUIRE(inputs.emitters.Size() == 1);
        CHECK(inputs.emitters[0].document == &scene.At<PlumeEmitterVersion>(handles.other)->graph);
        CHECK(inputs.emitters[0].particleSpawnOutput == Guid{});
        CHECK(inputs.rapidIterationValues.IsEmpty());
        CHECK(inputs.staticValues.IsEmpty());
        auto compiled = CompilePlumeSystem(inputs.Request());
        REQUIRE(static_cast<bool>(compiled));
        CHECK(!compiled.Value().succeeded);
        CHECK(SystemCount(compiled.Value(), PlumeCompileMessageCode::OutputNodeMissing) > 0);
    }

    scene.At<PlumeSystem>(handles.system)->emitters[0].emitterVersion = AssetRequestGuid(9);
    {
        PlumeCompilerTestLogs logs;
        LogInstallScope installed(logs.logs);
        PlumeSystemCompileInputs inputs(env.registry);
        auto built = BuildPlumeSystemCompileRequest(scene.Objects(), handles.system, false, inputs);
        REQUIRE(!built);
        CHECK(built.Error() == ErrorCode::NotFound);
        CHECK(logs.Count(LogLevel::Error, AssetRequestNoVersionError) == 1);
        CHECK(inputs.emitters.IsEmpty());
        CHECK(inputs.systemGraph == nullptr);
    }

    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    PlumeSystemCompileInputs inputs(env.registry);
    auto built = BuildPlumeSystemCompileRequest(scene.Objects(), handles.emitter, false, inputs);
    REQUIRE(!built);
    CHECK(built.Error() == ErrorCode::NotFound);
    CHECK(logs.Count(LogLevel::Error, AssetRequestBuiltError) == 1);
}

TEST(PlumeCompiler_SystemAssetRequestSlotsAndOutputs) {
    // 비활성 slot은 단계 스크립트의 즉시 상수·static 값을 모으지 않는다(겹침 Warning도 없다).
    // 출력 노드 property를 읽지 못하면 CorruptData와 Error 로그다. 실패하면 이미 채워진 out은
    // 그대로다.
    ScriptEnv env;
    SystemEmitterDoc emitterDoc(env);
    SystemDefaultChains(emitterDoc);
    SystemDoc systemDoc(env);
    const Guid systemSpawn = systemDoc.spawn;
    AssetRequestScene scene;
    REQUIRE(scene.ready);
    const AssetRequestHandles handles = AssetRequestBuildAsset(scene, env, emitterDoc, systemDoc);
    PlumeSystem* system = scene.At<PlumeSystem>(handles.system);
    system->emitters[0].enabled = false;
    {
        PlumeCompilerTestLogs logs;
        LogInstallScope installed(logs.logs);
        PlumeSystemCompileInputs inputs(env.registry);
        REQUIRE(static_cast<bool>(
            BuildPlumeSystemCompileRequest(scene.Objects(), handles.system, false, inputs)));
        REQUIRE(inputs.emitters.Size() == 1);
        CHECK(!inputs.emitters[0].enabled);
        CHECK(inputs.rapidIterationValues.IsEmpty());
        CHECK(inputs.staticValues.IsEmpty());
        CHECK(logs.Count(LogLevel::Warning, AssetRequestDuplicateWarning) == 0);
    }

    system->emitters[0].enabled = true;
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    PlumeSystemCompileInputs filled(env.registry);
    REQUIRE(static_cast<bool>(
        BuildPlumeSystemCompileRequest(scene.Objects(), handles.system, false, filled)));
    nodegraph::GraphNode* output = nullptr;
    for (nodegraph::Graph& graph : system->graph.graphs) {
        for (nodegraph::GraphNode& node : graph.nodes) {
            output = node.id == systemSpawn ? &node : output;
        }
    }

    REQUIRE(output != nullptr);
    output->properties.bytes.Clear();
    REQUIRE(output->properties.bytes.TryPushBack(AssetRequestCorruptByte).IsOk());
    auto built = BuildPlumeSystemCompileRequest(scene.Objects(), handles.system, false, filled);
    REQUIRE(!built);
    CHECK(built.Error() == ErrorCode::CorruptData);
    CHECK(logs.Count(LogLevel::Error, AssetRequestOutputError) == 1);
    CHECK(filled.emitters.Size() == 1);
    CHECK(filled.rapidIterationValues.Size() == 2);
    CHECK(filled.spawnOutput == systemSpawn);
}

TEST(PlumeCompiler_SystemAssetRequestEventHandlers) {
    // 이미터 버전의 처리기는 차례대로 옮겨지고(모든 필드), output은 stageId가 처리기 id인 꺼지지
    // 않은 ParticleEvent 출력이다(없거나 꺼졌으면 빈 id — 합성 검사가 OutputNodeMissing을 낸다).
    // emitterDependencies는 버전 배열을 가리킨다(08.21.2절).
    ScriptEnv env;
    SystemEmitterDoc emitterDoc(env);
    SystemDefaultChains(emitterDoc);
    const Guid firstId = AssetRequestGuid(AssetRequestFirstHandler);
    const Guid secondId = AssetRequestGuid(AssetRequestSecondHandler);
    const Guid thirdId = AssetRequestGuid(AssetRequestThirdHandler);
    const auto addOutput = [&](Guid stageId) noexcept {
        PlumeOutputNodeProperties properties(env.allocator);
        properties.role = PlumeScriptRole::ParticleEvent;
        properties.stageId = stageId;
        return emitterDoc.doc.Add(PlumeNodeKind::Output, properties);
    };
    // 다른 처리기 출력이 앞에 있어도 stageId로 고른다. 셋째 처리기의 출력은 꺼져 있다.
    const Guid secondOutput = addOutput(secondId);
    const Guid firstOutput = addOutput(firstId);
    emitterDoc.doc.Disable(addOutput(thirdId));

    SystemDoc systemDoc(env);
    AssetRequestScene scene;
    REQUIRE(scene.ready);
    const AssetRequestHandles handles = AssetRequestBuildAsset(scene, env, emitterDoc, systemDoc);
    PlumeEmitterVersion* version = scene.At<PlumeEmitterVersion>(handles.exposed);
    PlumeEventHandler first;
    first.id = firstId;
    first.mode = PlumeScriptExecutionMode::SpawnedParticles;
    first.spawnNumber = AssetRequestSpawnNumber;
    first.maxEventsPerFrame = AssetRequestMaxEvents;
    first.sourceEmitterId = StageEmitterId(0);
    first.sourceEventName = env.Intern("LocationEvent");
    first.randomSpawnNumber = true;
    first.minSpawnNumber = AssetRequestMinSpawn;
    first.updateInitialValues = false;
    PlumeEventHandler second;
    second.id = secondId;
    PlumeEventHandler third;
    third.id = thirdId;
    REQUIRE(version->eventHandlers.TryPushBack(first).IsOk());
    REQUIRE(version->eventHandlers.TryPushBack(second).IsOk());
    REQUIRE(version->eventHandlers.TryPushBack(third).IsOk());
    REQUIRE(
        version->emitterDependencies.TryPushBack(AssetRequestGuid(AssetRequestDependency)).IsOk());

    PlumeSystemCompileInputs inputs(env.registry);
    REQUIRE(static_cast<bool>(
        BuildPlumeSystemCompileRequest(scene.Objects(), handles.system, false, inputs)));
    PlumeSystemCompileInputs moved = Move(inputs);
    const PlumeSystemCompileRequest request = moved.Request();
    REQUIRE(request.emitters.Size() == 1);
    const PlumeSystemCompileEmitter& emitter = request.emitters[0];
    REQUIRE(emitter.eventHandlers.Size() == 3);
    const PlumeSystemCompileEventHandler& copied = emitter.eventHandlers[0];
    CHECK(copied.id == firstId && copied.output == firstOutput);
    CHECK(copied.mode == PlumeScriptExecutionMode::SpawnedParticles);
    CHECK(copied.spawnNumber == AssetRequestSpawnNumber);
    CHECK(copied.maxEventsPerFrame == AssetRequestMaxEvents);
    CHECK(copied.minSpawnNumber == AssetRequestMinSpawn);
    CHECK(copied.sourceEmitterId == StageEmitterId(0));
    CHECK(copied.sourceEventName == env.Intern("LocationEvent"));
    CHECK(copied.randomSpawnNumber && !copied.updateInitialValues);
    CHECK(emitter.eventHandlers[1].id == secondId);
    CHECK(emitter.eventHandlers[1].output == secondOutput);
    CHECK(emitter.eventHandlers[1].mode == PlumeScriptExecutionMode::EveryParticle);
    CHECK(emitter.eventHandlers[1].updateInitialValues);
    CHECK(emitter.eventHandlers[2].id == thirdId);
    CHECK(emitter.eventHandlers[2].output == Guid());
    REQUIRE(emitter.emitterDependencies.Size() == 1);
    CHECK(emitter.emitterDependencies[0] == AssetRequestGuid(AssetRequestDependency));
    CHECK(emitter.emitterDependencies.Data() == version->emitterDependencies.View().Data());

    // 만든 요청을 컴파일하면 꺼진 출력의 처리기가 OutputNodeMissing, 이 시스템에 없는 의존
    // 이미터(AssetRequestDependency)가 EmitterNotFound다(요청 검사 — 08.21.2절).
    auto compiled = CompilePlumeSystem(request);
    REQUIRE(static_cast<bool>(compiled));
    CHECK(!compiled.Value().succeeded);
    CHECK(SystemCount(compiled.Value(), PlumeCompileMessageCode::OutputNodeMissing) == 1);
    CHECK(SystemCount(compiled.Value(), PlumeCompileMessageCode::EmitterNotFound) == 1);
    CHECK(compiled.Value().messages.Size() == 2);
}

TEST(PlumeCompiler_SystemAssetRequestSimStages) {
    // 이미터 버전의 시뮬레이션 단계는 꺼진 것까지 차례대로 요청에 들어가고(단계 값은 버전 원소를
    // 가리킨다), output은 stageId가 단계 id인 ParticleSimulationStage 출력이다(없으면 빈 id).
    // 묶음 반복은 버전 배열을 가리킨다(08.32.3절).
    ScriptEnv env;
    SystemEmitterDoc emitterDoc(env);
    SystemDefaultChains(emitterDoc);
    const Guid firstId = AssetRequestGuid(AssetRequestFirstStage);
    const Guid secondId = AssetRequestGuid(AssetRequestSecondStage);
    PlumeOutputNodeProperties properties(env.allocator);
    properties.role = PlumeScriptRole::ParticleSimulationStage;
    properties.stageId = firstId;
    const Guid firstOutput = emitterDoc.doc.Add(PlumeNodeKind::Output, properties);

    SystemDoc systemDoc(env);
    AssetRequestScene scene;
    REQUIRE(scene.ready);
    const AssetRequestHandles handles = AssetRequestBuildAsset(scene, env, emitterDoc, systemDoc);
    PlumeEmitterVersion* version = scene.At<PlumeEmitterVersion>(handles.exposed);
    PlumeSimulationStage first(env.allocator);
    first.id = firstId;
    first.name = env.Intern("Pressure");
    PlumeSimulationStage second(env.allocator);
    second.id = secondId;
    second.enabled = false;
    REQUIRE(version->simStages.TryPushBack(Move(first)).IsOk());
    REQUIRE(version->simStages.TryPushBack(Move(second)).IsOk());
    PlumeSimStageLoop loop;
    loop.stageNameStart = env.Intern("Pressure");
    loop.stageNameEnd = env.Intern("Pressure");
    loop.numLoops = AssetRequestStageLoops;
    REQUIRE(version->simStageLoops.TryPushBack(loop).IsOk());

    PlumeSystemCompileInputs inputs(env.registry);
    REQUIRE(static_cast<bool>(
        BuildPlumeSystemCompileRequest(scene.Objects(), handles.system, false, inputs)));
    PlumeSystemCompileInputs moved = Move(inputs);
    const PlumeSystemCompileRequest request = moved.Request();
    REQUIRE(request.emitters.Size() == 1);
    const PlumeSystemCompileEmitter& emitter = request.emitters[0];
    REQUIRE(emitter.simStages.Size() == 2);
    CHECK(emitter.simStages[0].stage == &version->simStages[0]);
    CHECK(emitter.simStages[0].output == firstOutput);
    CHECK(emitter.simStages[1].stage == &version->simStages[1]);
    CHECK(emitter.simStages[1].output == Guid());
    REQUIRE(emitter.simStageLoops.Size() == 1);
    CHECK(emitter.simStageLoops.Data() == version->simStageLoops.View().Data());

    // 자산 이미터는 CPU라 켜진 단계 하나만 SimulationStagesNotSupportedOnCpu다(꺼진 단계는 보지
    // 않는다 — 8.32.4절 1항).
    auto compiled = CompilePlumeSystem(request);
    REQUIRE(static_cast<bool>(compiled));
    CHECK(!compiled.Value().succeeded);
    CHECK(SystemOnly(compiled.Value(), PlumeCompileMessageCode::SimulationStagesNotSupportedOnCpu,
                     "Pressure"));
}

TEST(PlumeCompiler_SystemAssetRequestBadValues) {
    // 모르는 타입 NotFound, static 값 타입이 int32 기반이 아님·길이 4가 아님·position 24 byte가
    // 아님 CorruptData(모두 Error 로그).
    struct BadCase {
        StringView type;
        bool isStatic;
        usize bytes;
        ErrorCode error;
        StringView log;
    };
    const BadCase cases[] = {
        {"NoSuchType", false, 4, ErrorCode::NotFound, AssetRequestUnknownTypeError},
        {"float", true, 4, ErrorCode::CorruptData, AssetRequestCorruptError},
        {"int", true, 8, ErrorCode::CorruptData, AssetRequestCorruptError},
        {"position", false, 12, ErrorCode::CorruptData, AssetRequestCorruptError}};
    for (const BadCase& bad : cases) {
        ScriptEnv env;
        SystemEmitterDoc emitterDoc(env);
        SystemDefaultChains(emitterDoc);
        SystemDoc systemDoc(env);
        AssetRequestScene scene;
        REQUIRE(scene.ready);
        const AssetRequestHandles handles =
            AssetRequestBuildAsset(scene, env, emitterDoc, systemDoc);
        uint8 zeros[24] = {};
        PlumeScript* update = scene.At<PlumeScript>(handles.particleUpdate);
        REQUIRE(
            update->liveConstants
                .TryPushBack(AssetRequestParameter(env, "Constants.A.Bad", bad.type, bad.isStatic,
                                                   Span<const uint8>(zeros, bad.bytes)))
                .IsOk());
        PlumeCompilerTestLogs logs;
        LogInstallScope installed(logs.logs);
        PlumeSystemCompileInputs inputs(env.registry);
        auto built = BuildPlumeSystemCompileRequest(scene.Objects(), handles.system, false, inputs);
        REQUIRE(!built);
        CHECK(built.Error() == bad.error);
        CHECK(logs.Count(LogLevel::Error, bad.log) == 1);
        CHECK(inputs.emitters.IsEmpty());
        CHECK(inputs.systemGraph == nullptr);
    }
}

TEST(PlumeCompiler_SystemAssetRequestMissingSystemOutput) {
    // 시스템 그래프의 갱신 출력 노드가 꺼져 있으면 찾지 못해 빈 id이고, 만든 요청의 컴파일은
    // OutputNodeMissing이다.
    ScriptEnv env;
    SystemEmitterDoc emitterDoc(env);
    SystemDefaultChains(emitterDoc);
    SystemDoc systemDoc(env);
    systemDoc.doc.Disable(systemDoc.update);
    AssetRequestScene scene;
    REQUIRE(scene.ready);
    const AssetRequestHandles handles = AssetRequestBuildAsset(scene, env, emitterDoc, systemDoc);
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    PlumeSystemCompileInputs inputs(env.registry);
    REQUIRE(static_cast<bool>(
        BuildPlumeSystemCompileRequest(scene.Objects(), handles.system, false, inputs)));
    CHECK(inputs.spawnOutput != Guid{});
    CHECK(inputs.updateOutput == Guid{});
    auto compiled = CompilePlumeSystem(inputs.Request());
    REQUIRE(static_cast<bool>(compiled));
    CHECK(!compiled.Value().succeeded);
    CHECK(SystemCount(compiled.Value(), PlumeCompileMessageCode::OutputNodeMissing) > 0);
}

namespace {

// names 가운데 name이 몇 번 있는가.
usize AssetRequestNameCount(ScriptEnv& env, Span<const Name> names, StringView name) noexcept {
    const Name wanted = env.Intern(name);
    usize count = 0;
    for (const Name entry : names) {
        count += entry == wanted ? 1 : 0;
    }

    return count;
}

// Sprite 렌더러를 버전에 더한다.
PlumeSpriteRendererProperties* AssetRequestAddSprite(AssetRequestScene& scene, ObjectHandle version,
                                                     StringView name) noexcept {
    const ObjectHandle sprite = scene.NewInner<PlumeSpriteRendererProperties>(version, name);
    Need(!sprite.IsNull() && scene.AddRef(version, &PlumeEmitterVersion::renderers, sprite),
         "sprite renderer failed");
    return scene.At<PlumeSpriteRendererProperties>(sprite);
}

} // namespace

TEST(PlumeCompiler_SystemAssetRequestRenderers) {
    // rendererAttributes: 켜진 렌더러의 입자 이름만 겹침 없이(Emitter 소스 모드의 암시 binding은
    // 빠지고 ExplicitParticles는 남음, User binding 빠짐, 머티리얼 attribute·enabledBinding 포함,
    // 정밀이면 이전 이름). rendererPreviousAttributes: 꺼진 렌더러도 포함·Emitter 소스 모드 제외·
    // 입자로 풀린 이름만(User 원 binding의 이전 이름 빠짐)·겹침 없이 이름 순. 정밀 판정은 프로젝트
    // 기본값을 따른다.
    ScriptEnv env;
    SystemEmitterDoc emitterDoc(env);
    SystemDefaultChains(emitterDoc);
    SystemDoc systemDoc(env);
    AssetRequestScene scene;
    REQUIRE(scene.ready);
    const AssetRequestHandles handles = AssetRequestBuildAsset(scene, env, emitterDoc, systemDoc);
    const StringView emitter = SystemEmitterA;
    using Mode = PlumeRendererSourceMode;
    PlumeSpriteRendererProperties* first = AssetRequestAddSprite(scene, handles.exposed, "First");
    REQUIRE(PlumeSetBindingName(first->colorBinding, "User.Tint", Mode::Particles, emitter));
    REQUIRE(PlumeSetBindingName(first->enabledBinding, "Particles.Show", Mode::Particles, emitter));
    PlumeMaterialAttributeBinding heat(TestAllocator());
    REQUIRE(heat.variableName.TryAssign("Particles.Heat"));
    REQUIRE(first->materialParameters.attributeBindings.TryPushBack(Move(heat)));
    PlumeSpriteRendererProperties* off = AssetRequestAddSprite(scene, handles.exposed, "Off");
    off->enabled = false;
    off->motionVectorSetting = PlumeRendererMotionVectorSetting::Precise;
    REQUIRE(
        PlumeSetBindingName(off->velocityBinding, "Particles.OtherVel", Mode::Particles, emitter));
    REQUIRE(PlumeSetBindingName(off->spriteSizeBinding, "User.Size", Mode::Particles, emitter));
    PlumeSpriteRendererProperties* source = AssetRequestAddSprite(scene, handles.exposed, "Source");
    source->sourceMode = Mode::Emitter;
    source->motionVectorSetting = PlumeRendererMotionVectorSetting::Precise;
    REQUIRE(
        PlumeSetBindingName(source->colorBinding, "Particles.EmitterTint", Mode::Emitter, emitter));

    for (const bool precise : {true, false}) {
        PlumeSystemCompileInputs inputs(env.registry);
        inputs.renderDefaults.preciseMotionVectors = precise;
        REQUIRE(static_cast<bool>(
            BuildPlumeSystemCompileRequest(scene.Objects(), handles.system, false, inputs)));
        REQUIRE(inputs.emitters.Size() == 1);
        const Span<const Name> bound = inputs.emitters[0].rendererAttributes;
        CHECK(AssetRequestNameCount(env, bound, "Particles.Position") == 1);
        CHECK(AssetRequestNameCount(env, bound, "Particles.Show") == 1);
        CHECK(AssetRequestNameCount(env, bound, "Particles.Heat") == 1);
        CHECK(AssetRequestNameCount(env, bound, "Particles.EmitterTint") == 1);
        CHECK(AssetRequestNameCount(env, bound, "Particles.Color") == 0);
        CHECK(AssetRequestNameCount(env, bound, "Particles.OtherVel") == 0);
        CHECK(AssetRequestNameCount(env, bound, "User.Tint") == 0);
        CHECK(AssetRequestNameCount(env, bound, "Particles.Previous.Position") ==
              (precise ? 1u : 0u));
        for (const Name name : bound) {
            CHECK(AssetRequestNameCount(env, bound,
                                        env.registry.Names().Acquire(name).Value().View()) == 1);
        }

        // 첫 렌더러(AutoDetect)는 기본값이 정밀일 때만 이전 이름 여덟을, 꺼진 Precise 렌더러는 늘
        // 입자 이전 이름 일곱을 낸다(Velocity 대신 OtherVel, 크기는 User라 빠짐). Emitter 소스 모드
        // 렌더러는 내지 않는다.
        const Span<const Name> previous = inputs.emitters[0].rendererPreviousAttributes;
        CHECK(previous.Size() == (precise ? 9u : 7u));
        CHECK(AssetRequestNameCount(env, previous, "User.Previous.Size") == 0);
        CHECK(AssetRequestNameCount(env, previous, "Previous.User.Size") == 0);
        CHECK(AssetRequestNameCount(env, previous, "Particles.Previous.OtherVel") == 1);
        CHECK(AssetRequestNameCount(env, previous, "Particles.Previous.Velocity") ==
              (precise ? 1u : 0u));
        CHECK(AssetRequestNameCount(env, previous, "Particles.Previous.EmitterTint") == 0);
        for (usize index = 1; index < previous.Size(); ++index) {
            CHECK(StringView::CompareBytes(
                      env.registry.Names().Acquire(previous[index - 1]).Value().View(),
                      env.registry.Names().Acquire(previous[index]).Value().View()) < 0);
        }

        auto compiled = CompilePlumeSystem(inputs.Request());
        REQUIRE(static_cast<bool>(compiled));
        CHECK(compiled.Value().succeeded);
    }
}

namespace {

// 자산 요청 경로로 만든 요청의 컴파일 키다. 요청·키를 만들지 못하면 실패를 기록하고 빈 키를 낸다.
ContentHash AssetRequestRendererKey(AssetRequestScene& scene, ScriptEnv& env,
                                    const AssetRequestHandles& handles, bool forCook,
                                    bool precise) {
    PlumeSystemCompileInputs inputs(env.registry);
    inputs.renderDefaults.preciseMotionVectors = precise;
    const bool built = static_cast<bool>(
        BuildPlumeSystemCompileRequest(scene.Objects(), handles.system, forCook, inputs));
    CHECK(built);
    if (!built) {
        return ContentHash{};
    }

    CHECK(inputs.trimAttributes == forCook);
    auto key = ComputePlumeSystemCompileKey(inputs.Request());
    CHECK(static_cast<bool>(key));
    if (!key) {
        return ContentHash{};
    }

    return key.Value();
}

} // namespace

TEST(PlumeCompiler_SystemAssetRequestRendererKey) {
    // 다듬기를 끈 편집 요청도 정밀 판정이 바뀌면 키가 바뀐다(rendererPreviousAttributes는 늘 키에
    // 들어감). 다듬기를 켠 쿠킹 요청에서 이름에 영향 없는 렌더러 필드(정렬·정렬 순서 힌트·정렬
    // 방식)는 키를 바꾸지 않고, 묶은 입자 이름을 바꾸면 키가 바뀐다.
    ScriptEnv env;
    SystemEmitterDoc emitterDoc(env);
    SystemDefaultChains(emitterDoc);
    SystemDoc systemDoc(env);
    AssetRequestScene scene;
    REQUIRE(scene.ready);
    const AssetRequestHandles handles = AssetRequestBuildAsset(scene, env, emitterDoc, systemDoc);
    PlumeSpriteRendererProperties* sprite = AssetRequestAddSprite(scene, handles.exposed, "Sprite");

    const ContentHash editPlain = AssetRequestRendererKey(scene, env, handles, false, false);
    const ContentHash editPrecise = AssetRequestRendererKey(scene, env, handles, false, true);
    CHECK(editPlain != editPrecise);
    CHECK(AssetRequestRendererKey(scene, env, handles, false, false) == editPlain);

    const ContentHash cooked = AssetRequestRendererKey(scene, env, handles, true, false);
    sprite->sortMode = PlumeSortMode::ViewDistance;
    sprite->sortOrderHint = 7;
    sprite->alignment = PlumeSpriteAlignment::VelocityAligned;
    CHECK(AssetRequestRendererKey(scene, env, handles, true, false) == cooked);

    REQUIRE(PlumeSetBindingName(sprite->colorBinding, "Particles.OtherColor",
                                PlumeRendererSourceMode::Particles, SystemEmitterA));
    CHECK(AssetRequestRendererKey(scene, env, handles, true, false) != cooked);
}

namespace {

// type 렌더러를 버전에 더한다(PU7a 렌더러 종류 — Sprite와 같은 꼴).
template <class T>
T* AssetRequestAddRenderer(AssetRequestScene& scene, ObjectHandle version, StringView name) {
    const ObjectHandle renderer = scene.NewInner<T>(version, name);
    Need(!renderer.IsNull() && scene.AddRef(version, &PlumeEmitterVersion::renderers, renderer),
         "renderer failed");
    return scene.At<T>(renderer);
}

} // namespace

TEST(PlumeCompiler_SystemAssetRequestRibbonMeshLight) {
    // PU7a 렌더러도 같은 경로로 이름을 낸다(10.14.3절). rendererAttributes: 켜진 Ribbon의 너비·
    // UniqueID(linkOrderUseUniqueId), 켜진 Light의 반경, 꺼진 Mesh와 Emitter 소스 모드 Mesh의 암시
    // binding은 없음, Emitter 소스 모드의 명시 입자 binding은 있음. rendererPreviousAttributes:
    // Ribbon 넷(정밀일 때), 꺼진 Precise Mesh 다섯(늘), Emitter 소스 모드 Mesh 없음, Light 없음.
    ScriptEnv env;
    SystemEmitterDoc emitterDoc(env);
    SystemDefaultChains(emitterDoc);
    SystemDoc systemDoc(env);
    AssetRequestScene scene;
    REQUIRE(scene.ready);
    const AssetRequestHandles handles = AssetRequestBuildAsset(scene, env, emitterDoc, systemDoc);
    const StringView emitter = SystemEmitterA;
    using Mode = PlumeRendererSourceMode;
    REQUIRE(AssetRequestAddRenderer<PlumeRibbonRendererProperties>(scene, handles.exposed,
                                                                   "Ribbon") != nullptr);
    PlumeMeshRendererProperties* off =
        AssetRequestAddRenderer<PlumeMeshRendererProperties>(scene, handles.exposed, "Off");
    REQUIRE(off != nullptr);
    off->enabled = false;
    off->motionVectorSetting = PlumeRendererMotionVectorSetting::Precise;
    PlumeMeshRendererProperties* source =
        AssetRequestAddRenderer<PlumeMeshRendererProperties>(scene, handles.exposed, "Source");
    REQUIRE(source != nullptr);
    source->sourceMode = Mode::Emitter;
    source->motionVectorSetting = PlumeRendererMotionVectorSetting::Precise;
    REQUIRE(PlumeSetBindingName(source->velocityBinding, "Particles.EmitterVel", Mode::Emitter,
                                emitter));
    REQUIRE(AssetRequestAddRenderer<PlumeLightRendererProperties>(scene, handles.exposed,
                                                                  "Light") != nullptr);

    for (const bool precise : {true, false}) {
        PlumeSystemCompileInputs inputs(env.registry);
        inputs.renderDefaults.preciseMotionVectors = precise;
        REQUIRE(static_cast<bool>(
            BuildPlumeSystemCompileRequest(scene.Objects(), handles.system, false, inputs)));
        REQUIRE(inputs.emitters.Size() == 1);
        const Span<const Name> bound = inputs.emitters[0].rendererAttributes;
        CHECK(AssetRequestNameCount(env, bound, "Particles.RibbonWidth") == 1);
        CHECK(AssetRequestNameCount(env, bound, "Particles.UniqueID") == 1);
        CHECK(AssetRequestNameCount(env, bound, "Particles.LightRadius") == 1);
        CHECK(AssetRequestNameCount(env, bound, "Particles.EmitterVel") == 1);
        CHECK(AssetRequestNameCount(env, bound, "Particles.Scale") == 0);
        CHECK(AssetRequestNameCount(env, bound, "Particles.MeshOrientation") == 0);

        const Span<const Name> previous = inputs.emitters[0].rendererPreviousAttributes;
        CHECK(previous.Size() == (precise ? 8u : 5u));
        CHECK(AssetRequestNameCount(env, previous, "Particles.Previous.Scale") == 1);
        CHECK(AssetRequestNameCount(env, previous, "Particles.Previous.MeshOrientation") == 1);
        CHECK(AssetRequestNameCount(env, previous, "Particles.Previous.CameraOffset") == 1);
        CHECK(AssetRequestNameCount(env, previous, "Particles.Previous.Velocity") == 1);
        CHECK(AssetRequestNameCount(env, previous, "Particles.Previous.Position") == 1);
        CHECK(AssetRequestNameCount(env, previous, "Particles.Previous.RibbonWidth") ==
              (precise ? 1u : 0u));
        CHECK(AssetRequestNameCount(env, previous, "Particles.Previous.RibbonFacing") ==
              (precise ? 1u : 0u));
        CHECK(AssetRequestNameCount(env, previous, "Particles.Previous.RibbonTwist") ==
              (precise ? 1u : 0u));
        CHECK(AssetRequestNameCount(env, previous, "Particles.Previous.EmitterVel") == 0);
        CHECK(AssetRequestNameCount(env, previous, "Particles.Previous.LightRadius") == 0);
        for (usize index = 1; index < previous.Size(); ++index) {
            CHECK(StringView::CompareBytes(
                      env.registry.Names().Acquire(previous[index - 1]).Value().View(),
                      env.registry.Names().Acquire(previous[index]).Value().View()) < 0);
        }

        auto compiled = CompilePlumeSystem(inputs.Request());
        REQUIRE(static_cast<bool>(compiled));
        CHECK(compiled.Value().succeeded);
    }
}

TEST(PlumeCompiler_SystemAssetRequestRibbonLinkOrderKey) {
    // 다듬기를 켠 쿠킹 요청에서 Ribbon linkOrderUseUniqueId는 UniqueID 이름을 더하고 빼므로 키를
    // 바꾼다. 이름에 영향 없는 필드(그리기 방향)는 키를 바꾸지 않는다.
    ScriptEnv env;
    SystemEmitterDoc emitterDoc(env);
    SystemDefaultChains(emitterDoc);
    SystemDoc systemDoc(env);
    AssetRequestScene scene;
    REQUIRE(scene.ready);
    const AssetRequestHandles handles = AssetRequestBuildAsset(scene, env, emitterDoc, systemDoc);
    PlumeRibbonRendererProperties* ribbon =
        AssetRequestAddRenderer<PlumeRibbonRendererProperties>(scene, handles.exposed, "Ribbon");
    REQUIRE(ribbon != nullptr);
    const ContentHash withId = AssetRequestRendererKey(scene, env, handles, true, false);
    ribbon->drawDirection = PlumeRibbonDrawDirection::BackToFront;
    CHECK(AssetRequestRendererKey(scene, env, handles, true, false) == withId);
    ribbon->linkOrderUseUniqueId = false;
    CHECK(AssetRequestRendererKey(scene, env, handles, true, false) != withId);
}

} // namespace rocks::plume_compiler_test

#endif
