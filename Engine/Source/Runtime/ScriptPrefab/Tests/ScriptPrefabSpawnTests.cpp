#include "../../AssetRuntime/Tests/ManagerTestSupport.h"

#include <Core/Error.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/StringBuilder.h>
#include <Object/PropertyPath.h>
#include <Prefab/PrefabAsset.generated.h>
#include <Prefab/PrefabBody.h>
#include <Prefab/PrefabLimits.h>
#include <Prefab/PrefabModule.h>
#include <Prefab/PrefabRevision.h>
#include <Prefab/PrefabSubsystem.h>
#include <ScriptAssets/ScriptAssetBridge.h>
#include <ScriptPrefab/ScriptPrefabBridge.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptRuntime/Tests/ScriptRuntimeTestSupport.h>
#include <ScriptWorld/ScriptSession.h>
#include <ScriptWorld/ScriptWorldContext.generated.h>
#include <ScriptWorld/ScriptWorldModule.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <ScriptWorld/Tests/ScriptWorldTestSupport.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>
#include <WorldBody/WorldBody.h>
#include <WorldTestFixtures/PrefabFixture.generated.h>
#include <WorldTestFixtures/SubobjectFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>
#include <stdio.h>

// `World.Spawn(prefab, at)` 시험이다(Docs/Design/ScriptRuntime/25-EI4-Plan.ko.md 29.21절 EI4b3):
// 쿠킹한 PrefabAsset 패키지 둘(SubobjectActor 하나·Awake가 실패하는 PrefabHookActor 하나)을
// AssetManager에 올리고, ScriptWorld·Prefab Subsystem을 둔 게임 World에서 스크립트가 prefab을
// 로드해 만든다. 성공은 `at` 위치의 Actor, hook 실패는 `Error.SpawnFailed`이고, 스크립트가 prefab
// 값을 놓아도 만든 Actor가 사는 동안 prefab이 상주한다. 에셋 bridge 없는 install과 다른 모양의
// schema 선언은 거부된다.
using namespace rocks;
using namespace rocks::asset_test;
using namespace rocks::test::script_runtime;
using namespace rocks::test::script_world;
using world_fixture::PrefabHookActor;
using world_fixture::SubobjectActor;
namespace script_prefab_spawn_tests_file {

namespace {

constexpr usize SchemaBytes = 4096;
constexpr double Frame = 1.0 / 60.0;
constexpr uint64 SourceContextKind = 0x53505253ull;
constexpr uint64 PackageContextHigh = 0x53505250ull;
// 장면 패키지 id다(SubobjectActor prefab·Awake가 실패하는 PrefabHookActor prefab).
constexpr uint64 CratePrefab = 1;
constexpr uint64 BrokenPrefab = 2;
constexpr uint32 BodyBulkId = 1;
// 손으로 쓴 쿠킹 패키지의 쿠킹 키 표지다(Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.2절 C1 — 구성
// 칸과 EditorOnly 노드가 없는 평범한 prefab은 평탄화해도 같은 본문이라 쿠킹 칸은 키만 둔다).
constexpr uint8 CookedRevisionMark = 0x43;
// Tick·Settle 한 쌍을 되풀이하는 상한이다(로드·재개는 몇 번 안에 끝난다 — 시간 기다림이 아니다).
constexpr uint32 MaxRounds = 8;
// 스크립트가 넘기는 위치다(Maker의 `at`).
constexpr double SpawnX = 100.0;
constexpr double SpawnY = 200.0;

// `World.Spawn`은 ScriptPrefabSpawnFunctionId(0x53505046·0x5350415701)로 선언한다.
constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true },
{ "name": "Error", "id": "53524553000000000000000000000001", "kind": "enum", "cases": [ "NotFound", "InvalidArgument", "LoadFailed", "SpawnFailed", "NotAuthority", "AlreadyTraveling", "ModuleUnloading", "Unsupported", "Busy", "Failed" ] },
{ "name": "PrefabAsset", "id": @{PrefabAsset}, "kind": "asset" },
{ "name": "World", "id": @{ScriptWorldContext}, "kind": "object", "functions": [
  { "name": "Spawn", "id": "00000000535050460000005350415701", "parameters": [ { "name": "prefab", "type": "PrefabAsset" }, { "name": "at", "type": "Transform" } ], "returns": "Result<Actor>", "effects": [ "spawn" ] } ] }
] })";

// 같은 함수를 인자 없는 `Actor?` 반환으로 잘못 선언한 schema다(bind가 서술자로 거부한다).
constexpr StringView WrongSchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true },
{ "name": "Error", "id": "53524553000000000000000000000001", "kind": "enum", "cases": [ "NotFound", "InvalidArgument", "LoadFailed", "SpawnFailed", "NotAuthority", "AlreadyTraveling", "ModuleUnloading", "Unsupported", "Busy", "Failed" ] },
{ "name": "PrefabAsset", "id": @{PrefabAsset}, "kind": "asset" },
{ "name": "World", "id": @{ScriptWorldContext}, "kind": "object", "functions": [
  { "name": "Spawn", "id": "00000000535050460000005350415701", "returns": "Actor?", "effects": [ "spawn" ] } ] }
] })";

// Maker는 Start에서 Want를 로드하고 at 위치에 만든다. 성공이면 Made·Spawned, `Error.SpawnFailed`면
// Failed다. prefab 값은 Start가 끝나면 놓인다.
constexpr StringView Program = R"(class Maker : Actor {
    var Want: Soft<PrefabAsset>? = null;
    var Made: Actor? = null;
    var Spawned: int = 0;
    var Failed: int = 0;

    on Start() {
        if (let soft = Want) {
            let loaded = await soft.Load();
            if (let prefab = loaded.Value) {
                let result = World.Spawn(prefab, Transform(Location: vec3(100.0, 200.0, 0.0)));
                if (result.Error == Error.SpawnFailed) {
                    Failed += 1;
                } else if (let actor = result.Value) {
                    Made = actor;
                    Spawned += 1;
                }
            }
        }
    }
}
)";

// 하드 리터럴(29.32절 c4-D5): Start가 `/Game/P1`(Crate)을 리터럴로 만든다. 상주면 해석되어
// 성공하고, 아니면 해석 실패가 `Error.SpawnFailed`다.
constexpr StringView HardProgram = R"(class Maker : Actor {
    var Want: Soft<PrefabAsset>? = null;
    var Made: Actor? = null;
    var Spawned: int = 0;
    var Failed: int = 0;

    on Start() {
        let prefab: PrefabAsset = Asset("/Game/P1");
        let result = World.Spawn(prefab, Transform(Location: vec3(100.0, 200.0, 0.0)));
        if (result.Error == Error.SpawnFailed) {
            Failed += 1;
        } else if (let actor = result.Value) {
            Made = actor;
            Spawned += 1;
        }
    }
}
)";

constexpr StringView WrongProgram = R"(class Maker : Actor {
    var Want: Soft<PrefabAsset>? = null;
    var Made: Actor? = null;
    var Spawned: int = 0;
    var Failed: int = 0;

    on Start() {
        Made = World.Spawn();
    }
}
)";

constexpr TypeId MakerType{0, 0xE01};
constexpr Guid WantId{0, 0xE11};
constexpr Guid MadeId{0, 0xE12};
constexpr Guid SpawnedId{0, 0xE13};
constexpr Guid FailedId{0, 0xE14};

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Maker", "id": "00000000000000000000000000000e01", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Maker.Want", "id": "00000000000000000000000000000e11", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Maker.Made", "id": "00000000000000000000000000000e12", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Maker.Spawned", "id": "00000000000000000000000000000e13", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Maker.Failed", "id": "00000000000000000000000000000e14", "aliases": [], "retired": false }
] })json";

constexpr StringView Package = R"({ name: "Game", sparks: 1, profile: "full" })";

// 원형 Component NodeGuid를 순번으로 준다(노드마다 한 번 불린다).
Result<Guid> NextNodeGuid(ObjectHandle, void* user) noexcept {
    auto* next = static_cast<uint64*>(user);
    return Result<Guid>::Success(Guid{SourceContextKind, ++*next});
}

// 쿠킹 prefab 둘·AssetManager·bridge 둘·session과 게임 World 한 벌이다. 소멸은 Shutdown → EndWorld
// → World 소멸 → session 닫기 → bridge → AssetManager → 타입 순이다.
struct Scene {
    explicit Scene(AssetEnv& sceneEnv) noexcept
        : env(sceneEnv), rig(sceneEnv), crate(sceneEnv.allocator), broken(sceneEnv.allocator),
          schema(sceneEnv.allocator), compiled(sceneEnv.allocator), session(sceneEnv.allocator),
          reason(sceneEnv.allocator) {
    }

    ~Scene() {
        if (world) {
            CHECK(world->Shutdown().IsOk());
            if (session.BoundWorld() == world.Get()) {
                CHECK(session.EndWorld(*world).IsOk());
            }

            world.Reset();
        }

        CHECK(session.Close().IsOk());
        prefabBridge.Reset();
        assetBridge.Reset();
        if (source) {
            CHECK(source->Shutdown().IsOk());
        }

        source.Reset();
    }

    // 원형 World에 Actor 하나를 만들어 인코딩하고 Cooked 구성 표로 PrefabAsset 쿠킹 패키지를 쓴다.
    template <class T>
    bool WritePrefab(uint64 id, bool failAwake, Array<uint8>& out) noexcept {
        auto level = source->CreateLevel("Prefab");
        if (!level) {
            return false;
        }

        SpawnParams params;
        params.level = level.Value();
        auto actor = source->SpawnActor<T>(params);
        if (!actor) {
            return false;
        }

        if constexpr (IsSameV<T, PrefabHookActor>) {
            if (!source->With<PrefabHookActor>(actor.Value(), [&](PrefabHookActor& value) noexcept {
                    value.failAwake = failAwake;
                })) {
                return false;
            }
        }

        uint64 nextNode = id << 8;
        const PrefabNodeGuids guids{&NextNodeGuid, &nextNode};
        const ObjectHandle roots[] = {actor.Value()};
        PrefabBodyEncodeResult encoded(env.allocator);
        if (!EncodePrefabBody(env.allocator, source->Objects(), env.types, source->Access(),
                              Span<const ObjectHandle>(roots, 1), guids, encoded)) {
            return false;
        }

        WorldBodyDescription description(env.allocator);
        if (!DescribeWorldBody(env.allocator, source->Objects(), env.types, source->Access(),
                               encoded.bytes.View(), ClassDefaultsConfiguration::Cooked,
                               MakePrefabGraphLimits(), description)) {
            return false;
        }

        RegistryOptions options;
        options.names = &env.names;
        options.policy.packageNativeType = NativeTypeKey<rocks::Package>();
        options.policy.rejectWorldOnly = true;
        auto registry = UniquePtr<ObjectRegistry>::TryMake(
            env.allocator, env.allocator, env.types, ContextId{PackageContextHigh, id}, options);
        if (!registry) {
            return false;
        }

        ObjectRegistry& objects = *registry.Value();
        auto made = NewPackage(objects, objects.OwnerAccess(), FixedId(id), PackageKind::Cooked);
        if (!made) {
            return false;
        }

        const ObjectHandle asset =
            Make<PrefabAsset>(objects, GeneratedType<PrefabAsset>::Id(), made.Value().Handle(), "");
        PrefabAsset* prefab = Pointer<PrefabAsset>(objects, asset);
        if (prefab == nullptr) {
            return false;
        }

        TestBulkSource bulk;
        prefab->body = bulk.Add(BodyBulkId, encoded.bytes.View(), PackageBulkPlacement::Package);
        prefab->objectCount = description.objectCount;
        prefab->contentRevision =
            ComputePrefabContentRevision(encoded.bytes.View(), encoded.nodeInfo.View());
        prefab->cookedRevision.bytes[0] = CookedRevisionMark;
        // 쿠킹 본문은 늘 그래프 목록이다(여기서는 그래프 하나 — Docs/Design/Prefab/
        // 30-Pf8cPartialGraphs.ko.md 16.38.1절 E6).
        PrefabCookedGraph graph(env.allocator);
        graph.byteCount = static_cast<uint32>(encoded.bytes.Size());
        graph.nodeCount = description.objectCount;
        if (!prefab->nodeInfo.TryAppend(encoded.nodeInfo.View()) ||
            !prefab->bodyTypes.TryAppend(description.types.View()) ||
            !prefab->bodySubobjects.TryAppend(description.subobjects.View()) ||
            !graph.types.TryAppend(description.types.View()) ||
            !graph.subobjects.TryAppend(description.subobjects.View()) ||
            !prefab->cookedGraphs.TryPushBack(Move(graph))) {
            return false;
        }

        PackageWriteOptions write = CookedOptions();
        write.bulkSource = &bulk;
        Array<uint8> bytes = Write(env.allocator, objects, made.Value().Handle(), write);
        return !bytes.IsEmpty() && out.TryAppend(bytes.View());
    }

    // prefab 둘을 쿠킹해 AssetManager를 띄우고 컴파일한 모듈을 session에 더한다. withAssets가
    // 거짓이면 에셋 bridge를 session에 붙이지 않는다.
    bool Prepare(StringView schemaText = SchemaText, StringView program = Program,
                 bool withAssets = true) noexcept {
        if (!env.Ready() || !RegisterScriptWorldTypes(env.modules) ||
            !RegisterPrefabTypes(env.modules) ||
            !generated::WorldTestFixtures::RegisterModuleTypes(env.modules)) {
            return FailWith("register", "types");
        }

        WorldDesc sourceDesc;
        sourceDesc.name = "PrefabSource";
        sourceDesc.kind = WorldKind::Game;
        sourceDesc.context = {SourceContextKind, 1};
        sourceDesc.timeStep = {Frame, 0.25, 8};
        auto made = UniquePtr<World>::TryMake(env.allocator, env.allocator, env.types, sourceDesc);
        if (!made || !made.Value()->Initialize()) {
            return FailWith("source", "world");
        }

        source = Move(made.Value());
        if (!WritePrefab<SubobjectActor>(CratePrefab, false, crate) ||
            !WritePrefab<PrefabHookActor>(BrokenPrefab, true, broken)) {
            return FailWith("prefab", "cooked packages");
        }

        rig.scene.Add(CratePrefab).cookedPackage = crate.View();
        rig.scene.Add(BrokenPrefab).cookedPackage = broken.View();
        if (!rig.Cook() || !rig.Start()) {
            return FailWith("rig", "AssetManager");
        }

        auto assets = UniquePtr<ScriptAssetBridge>::TryMake(env.allocator, rig.manager.Get());
        if (!assets) {
            return FailWith("bridge", "allocation");
        }

        assetBridge = Move(assets.Value());
        auto prefabs = UniquePtr<ScriptPrefabBridge>::TryMake(env.allocator, *assetBridge);
        if (!prefabs) {
            return FailWith("bridge", "allocation");
        }

        prefabBridge = Move(prefabs.Value());
        if (!ExpandSchema(env.types, Span<const NamedTypeId>(), schemaText, schema)) {
            return FailWith("schema", schema.View());
        }

        module = compiled.Build(schema.View(), program, "Main.spark", Manifest, Package);
        if (module == nullptr) {
            return FailWith("compile", compiled.FirstDiagnostic());
        }

        if ((withAssets && !session.AddExtension(assetBridge->Extension())) ||
            !session.AddExtension(prefabBridge->Extension())) {
            return FailWith("extension", "bridges");
        }

        return session.AddModule(*module, reason) ? true : FailWith("module", reason.View());
    }

    // 게임 World를 만들어 초기화한다(Prefab Subsystem을 AssetManager에 붙인다). 실패하면 그 오류다.
    Result<void> MakeWorld() noexcept {
        subsystems[0] = ScriptWorldSubsystem::Type();
        subsystems[1] = PrefabSubsystem::Type();
        WorldDesc desc;
        desc.name = "PrefabSpawn";
        desc.kind = WorldKind::Game;
        desc.context = {0x53505257ull, 1};
        desc.objects.names = &env.names;
        desc.timeStep = {Frame, 0.25, 8};
        desc.subsystems = Span<const WorldSubsystemType>(subsystems, 2);
        desc.outerSubsystems = {&FindSession, &session};
        auto made = UniquePtr<World>::TryMake(env.allocator, env.allocator, env.types, desc);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        world = Move(made.Value());
        if (auto initialized = world->Initialize(); !initialized) {
            return initialized;
        }

        return world->GetSubsystem<PrefabSubsystem>()->BindManager(*rig.manager);
    }

    bool Start() noexcept {
        if (auto made = MakeWorld(); !made) {
            return FailWith("world", ErrorCodeName(made.Error()));
        }

        return world->BeginPlay() ? true : FailWith("world", "BeginPlay");
    }

    // Maker를 만들고 Start 전에(다음 Tick 전) Want를 package로 쓴다. 실패하면 null이다.
    ObjectHandle AddMaker(uint64 package) noexcept {
        auto maker = world->SpawnActor(MakerType);
        if (!maker) {
            return ObjectHandle{};
        }

        FieldValue value(env.allocator);
        value.kind = ValueKind::SoftObjectReference;
        value.guid = FixedId(package).value;
        const PathStep step{WantId};
        auto written = PathWrite(world->Objects(), world->Access(), maker.Value(),
                                 PropertyPath{Span<const PathStep>(&step, 1)}, value);
        return written ? maker.Value() : ObjectHandle{};
    }

    // field가 0이 아니게 될 때까지 Tick·Settle을 되풀이한다(상한 — 넘으면 false).
    bool RunUntil(ObjectHandle maker, Guid field) noexcept {
        for (uint32 round = 0; round < MaxRounds; ++round) {
            if (!world->Tick(Frame) || !rig.Settle()) {
                return FailWith("frame", "Tick or Settle");
            }

            if (IntOf(maker, field) != 0) {
                return true;
            }
        }

        return FailWith("frame", "the script did not finish");
    }

    bool Read(ObjectHandle object, Guid id, FieldValue& value) noexcept {
        const PathStep step{id};
        auto read = PathRead(world->Objects(), world->Access(), object,
                             PropertyPath{Span<const PathStep>(&step, 1)}, value);
        return read ? true : FailWith("read", ErrorCodeName(read.Error()));
    }

    int64 IntOf(ObjectHandle object, Guid id) noexcept {
        FieldValue value(env.allocator);
        return Read(object, id, value) ? value.signedInteger : -1;
    }

    ObjectHandle RefOf(ObjectHandle object, Guid id) noexcept {
        FieldValue value(env.allocator);
        return Read(object, id, value) ? value.reference : ObjectHandle{};
    }

    // Actor root의 상대 Transform이다(추적하지 않는 spawn은 at을 root에 굽는다).
    Transform RootTransformOf(ObjectHandle actor) noexcept {
        auto root =
            world->With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
        if (!root || root.Value().IsNull()) {
            return Transform{};
        }

        auto relative = world->With<SceneComponent>(
            root.Value(), [](SceneComponent& value) noexcept { return value.RelativeTransform(); });
        return relative ? relative.Value() : Transform{};
    }

    AssetEnv& env;
    ManagerRig rig;
    Array<uint8> crate;
    Array<uint8> broken;
    StringBuilder<SchemaBytes> schema;
    Compiled compiled;
    const sparks::BytecodeModule* module = nullptr;
    ScriptSession session;
    StringBuilder<256> reason;
    UniquePtr<World> source;
    UniquePtr<ScriptAssetBridge> assetBridge;
    UniquePtr<ScriptPrefabBridge> prefabBridge;
    WorldSubsystemType subsystems[2];
    UniquePtr<World> world;
};

} // namespace

// 성공: Maker의 Start가 prefab을 로드해 at에 만든다(Actor 하나, root가 (100, 200, 0)). 스크립트가
// prefab 값을 놓고 회수한 뒤에도 만든 Actor가 사는 동안 prefab이 상주한다(Prefab 장부 lease — SL
// 7장).
TEST(ScriptPrefab_SpawnPlacesActor) {
    Logs logs;
    AssetEnv env;
    Scene scene(env);
    REQUIRE(scene.Prepare());
    REQUIRE(scene.Start());
    const ObjectHandle maker = scene.AddMaker(CratePrefab);
    REQUIRE(!maker.IsNull());
    REQUIRE(scene.RunUntil(maker, SpawnedId));
    CHECK(scene.IntOf(maker, SpawnedId) == 1);
    CHECK(scene.IntOf(maker, FailedId) == 0);
    CHECK(scene.prefabBridge->SpawnCalls() == 1);
    CHECK(scene.prefabBridge->SpawnFailures() == 0);
    const ObjectHandle made = scene.RefOf(maker, MadeId);
    REQUIRE(!made.IsNull());
    const Transform root = scene.RootTransformOf(made);
    CHECK(root.translation.x == SpawnX);
    CHECK(root.translation.y == SpawnY);
    CHECK(scene.session.Runtime()->Session().Faults().Size() == 0);

    REQUIRE(scene.assetBridge->Collect());
    CHECK(scene.assetBridge->AssetCount() == 0);
    REQUIRE(scene.rig.Pump());
    CHECK(scene.rig.IsLoaded(CratePrefab));
}

// hook 실패: Awake가 실패하는 prefab은 `Error.SpawnFailed`이고 원인 Warning을 남기며 부른 쪽은
// 계속한다(fault 없음).
TEST(ScriptPrefab_HookFailureIsSpawnFailed) {
    Logs logs;
    AssetEnv env;
    Scene scene(env);
    REQUIRE(scene.Prepare());
    REQUIRE(scene.Start());
    const ObjectHandle maker = scene.AddMaker(BrokenPrefab);
    REQUIRE(!maker.IsNull());
    REQUIRE(scene.RunUntil(maker, FailedId));
    CHECK(scene.IntOf(maker, FailedId) == 1);
    CHECK(scene.IntOf(maker, SpawnedId) == 0);
    CHECK(scene.RefOf(maker, MadeId).IsNull());
    CHECK(scene.prefabBridge->SpawnFailures() == 1);
    CHECK(logs.Contains("it returns Error.SpawnFailed"));
    CHECK(scene.session.Runtime()->Session().Faults().Size() == 0);
}

// 하드 리터럴 성공(29.32절 c4-D4·D5): 미리 상주시킨 prefab의 리터럴은 Spawn이 해석해 만든다. 값을
// 놓고 회수하면 칸이 없어지고, 만든 Actor가 사는 동안 prefab은 상주한다.
TEST(ScriptPrefab_HardLiteralSpawns) {
    Logs logs;
    AssetEnv env;
    Scene scene(env);
    REQUIRE(scene.Prepare(SchemaText, HardProgram));
    REQUIRE(scene.Start());
    LoadTicket ticket = scene.rig.Request(CratePrefab);
    REQUIRE(scene.rig.Settle());
    REQUIRE(scene.rig.IsLoaded(CratePrefab));
    auto maker = scene.world->SpawnActor(MakerType);
    REQUIRE(maker);
    REQUIRE(scene.RunUntil(maker.Value(), SpawnedId));
    CHECK(scene.IntOf(maker.Value(), SpawnedId) == 1);
    CHECK(scene.IntOf(maker.Value(), FailedId) == 0);
    CHECK(scene.prefabBridge->SpawnFailures() == 0);
    const ObjectHandle made = scene.RefOf(maker.Value(), MadeId);
    REQUIRE(!made.IsNull());
    const Transform root = scene.RootTransformOf(made);
    CHECK(root.translation.x == SpawnX);
    CHECK(root.translation.y == SpawnY);
    CHECK(scene.session.Runtime()->Session().Faults().Size() == 0);

    REQUIRE(scene.assetBridge->Collect());
    CHECK(scene.assetBridge->AssetCount() == 0);
    ticket = LoadTicket();
    REQUIRE(scene.rig.Pump());
    CHECK(scene.rig.IsLoaded(CratePrefab));
}

// 하드 리터럴 해석 실패(29.32절 c4-D5): 상주가 아닌 prefab은 해석 Error 로그와
// `Error.SpawnFailed`이고 부른 쪽은 계속한다(fault 없음). Sparks가 로드를 시작하지 않는다.
TEST(ScriptPrefab_UnresolvedHardLiteralFails) {
    Logs logs;
    AssetEnv env;
    Scene scene(env);
    REQUIRE(scene.Prepare(SchemaText, HardProgram));
    REQUIRE(scene.Start());
    auto maker = scene.world->SpawnActor(MakerType);
    REQUIRE(maker);
    REQUIRE(scene.RunUntil(maker.Value(), FailedId));
    CHECK(scene.IntOf(maker.Value(), FailedId) == 1);
    CHECK(scene.IntOf(maker.Value(), SpawnedId) == 0);
    CHECK(scene.RefOf(maker.Value(), MadeId).IsNull());
    CHECK(scene.prefabBridge->SpawnFailures() == 1);
    CHECK(logs.Contains("could not be used: the asset is not resident"));
    CHECK(logs.Contains("the hard prefab reference is not resident"));
    CHECK(scene.session.Runtime()->Session().Faults().Size() == 0);
    CHECK(!scene.rig.IsLoaded(CratePrefab));
}

// bridge 순서: 에셋 bridge 없이 붙인 prefab bridge의 install은 실패하고(World 초기화 실패) 사유를
// 남긴다.
TEST(ScriptPrefab_NeedsAssetBridge) {
    Logs logs;
    AssetEnv env;
    Scene scene(env);
    REQUIRE(scene.Prepare(SchemaText, Program, false));
    CHECK(!scene.MakeWorld());
    CHECK(logs.Contains("needs the script asset bridge installed first"));
}

// 서술자: `World.Spawn`을 다른 모양(인자 없는 `Actor?`)으로 선언한 schema는 링크가 거부한다.
TEST(ScriptPrefab_DeclarationShapeChecked) {
    Logs logs;
    AssetEnv env;
    Scene scene(env);
    REQUIRE(scene.Prepare(WrongSchemaText, WrongProgram));
    CHECK(!scene.MakeWorld());
    CHECK(logs.Contains("but the bridge implements 'x,x,t>R<x>'"));
}

} // namespace script_prefab_spawn_tests_file
