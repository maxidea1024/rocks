#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <LevelAssets/LevelAdopt.h>
#include <LevelAssets/LevelBody.h>
#include <LevelAssets/LevelLoader.h>
#include <Object/ModuleRegistration.h>
#include <Object/PropertyPath.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptRuntime/Tests/ScriptRuntimeTestSupport.h>
#include <ScriptWorld/ScriptSession.h>
#include <ScriptWorld/ScriptWorldModule.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <ScriptWorld/Tests/RecordingRegeneration.h>
#include <ScriptWorld/Tests/ScriptWorldTestSupport.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/ChildActorComponent.generated.h>
#include <World/ChildActorComponent.h>
#include <World/Level.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/Streaming/StreamingSource.h>
#include <World/Streaming/IStreamingSourceProvider.h>
#include <World/World.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>
#include <WorldStreaming/WorldStreamingSubsystem.h>

#include <Base/InitializerList.h>

// R3 재생성(Docs/Design/ScriptRuntime/28-EI6-Plan.ko.md 32.42절 EI6c4b)의 끝까지 시험이다: World
// 프레임 끝에 적용한 기반 변경 reload가 그 클래스(와 파생)의 Actor를 같은 Entity의 새 Actor로
// 바꾸고 쓴 필드·owner를 옮기며 다른 스크립트 참조를 새 Actor로 돌린다. Start는 새 생명이라 다시
// 돈다. 종료 hook은 바뀐 클래스 객체를 만들 수 없다(32.44절 c4c-D1 — 생성 실패, reload는 이어진다).
using namespace rocks;
using namespace rocks::test::script_runtime;
using namespace rocks::test::script_world;
namespace script_world_regeneration_tests_file {

namespace {

constexpr double Frame = 1.0 / 60.0;

// `World.SpawnActor`는 ScriptWorldSpawnActorFunctionId로 선언한다(ScriptWorldSpawnActorTests와
// 같다).
constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true },
{ "name": "Error", "id": "53524553000000000000000000000001", "kind": "enum", "cases": [ "NotFound", "InvalidArgument", "LoadFailed", "SpawnFailed", "NotAuthority", "AlreadyTraveling", "ModuleUnloading", "Unsupported", "Busy", "Failed" ] },
{ "name": "World", "id": @{World}, "kind": "object", "functions": [
  { "name": "SpawnActor", "id": "00000000535753410000005350415701", "parameters": [ { "name": "type", "type": "Class<Actor>" }, { "name": "at", "type": "Transform" } ], "returns": "Result<Actor>", "effects": [ "spawn" ] } ] }
] })";

// 첫 revision: Walker(와 파생 Runner)는 Actor에서 바로 나온다. Disable에서 Spawn 클래스가 있으면
// 그 Actor를 만든다(종료 중 생성 시험 — Steps가 3이 되면 그만둔다, World 종료가 만들지 않게).
constexpr StringView ProgramV1 = R"(open class Walker : Actor {
    var Steps: int = 0;
    var Starts: int = 0;
    var Buddy: Actor?;
    var Spawn: Class<Actor>? = null;
    var Fragile: int = 0;

    on Start() {
        Starts += 1;
    }

    on Tick() {
        Steps += 1;
    }

    on Disable() {
        if (Steps >= 3) {
            return;
        }

        if (let chosen = Spawn) {
            let made = World.SpawnActor(chosen, Transform(Location: vec3(0.0, 0.0, 0.0)));
            if (let actor = made.Value) {
                Buddy = actor;
            }
        }
    }
}

class Runner : Walker {
    var Pace: int = 0;
}

class Watcher : Actor {
    var Target: Actor?;
}
)";

// Walker의 기반을 새 Sparks 클래스 Base로 바꾼 revision이다(R3 — 재생성).
constexpr StringView ProgramRebase = R"(open class Base : Actor {
    var Level: int = 7;
}

open class Walker : Base {
    // 새 revision의 Awake는 Fragile이면 fault다(재생성 생성 끝 실패 격리 — 31장 32.68절).
    on Awake() {
        if (Fragile > 0) {
            Assert(false, "fragile awake");
        }
    }

    var Steps: int = 0;
    var Starts: int = 0;
    var Buddy: Actor?;
    var Spawn: Class<Actor>? = null;
    var Fragile: int = 0;

    on Start() {
        Starts += 1;
    }

    on Tick() {
        Steps += 1;
    }

    on Disable() {
        if (Steps >= 3) {
            return;
        }

        if (let chosen = Spawn) {
            let made = World.SpawnActor(chosen, Transform(Location: vec3(0.0, 0.0, 0.0)));
            if (let actor = made.Value) {
                Buddy = actor;
            }
        }
    }
}

class Runner : Walker {
    var Pace: int = 0;
}

class Watcher : Actor {
    var Target: Actor?;
}
)";

// 첫 revision의 안정 ID다(Base가 없다).
constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Walker", "id": "00000000000000000000000000000e01", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Runner", "id": "00000000000000000000000000000e02", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Watcher", "id": "00000000000000000000000000000e03", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Walker.Steps", "id": "00000000000000000000000000000e11", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Walker.Starts", "id": "00000000000000000000000000000e12", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Walker.Buddy", "id": "00000000000000000000000000000e13", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Walker.Spawn", "id": "00000000000000000000000000000e14", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Runner.Pace", "id": "00000000000000000000000000000e15", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Walker.Fragile", "id": "00000000000000000000000000000e18", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Watcher.Target", "id": "00000000000000000000000000000e16", "aliases": [], "retired": false }
] })json";

// 기반 변경 revision의 안정 ID다(Base와 그 필드를 더했다).
constexpr StringView RebaseManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Walker", "id": "00000000000000000000000000000e01", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Runner", "id": "00000000000000000000000000000e02", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Watcher", "id": "00000000000000000000000000000e03", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Base", "id": "00000000000000000000000000000e04", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Walker.Steps", "id": "00000000000000000000000000000e11", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Walker.Starts", "id": "00000000000000000000000000000e12", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Walker.Buddy", "id": "00000000000000000000000000000e13", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Walker.Spawn", "id": "00000000000000000000000000000e14", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Runner.Pace", "id": "00000000000000000000000000000e15", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Walker.Fragile", "id": "00000000000000000000000000000e18", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Watcher.Target", "id": "00000000000000000000000000000e16", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Base.Level", "id": "00000000000000000000000000000e17", "aliases": [], "retired": false }
] })json";

constexpr TypeId WalkerType{0, 0xe01};
constexpr TypeId RunnerType{0, 0xe02};
constexpr TypeId WatcherType{0, 0xe03};
constexpr Guid StepsId{0, 0xe11};
constexpr Guid StartsId{0, 0xe12};
constexpr Guid BuddyId{0, 0xe13};
constexpr Guid SpawnId{0, 0xe14};
constexpr Guid TargetId{0, 0xe16};
constexpr Guid LevelId{0, 0xe17};
constexpr Guid FragileId{0, 0xe18};

const WorldSubsystemType ScriptOnly[] = {ScriptWorldSubsystem::Type()};

// 타입·컴파일(두 revision)·session·World 하나다. 소멸은 World Shutdown → EndWorld → World 소멸 →
// session Close → 타입 순이다.
struct Fixture {
    Fixture() noexcept
        : types(allocator), modules(types, allocator), schema(allocator), first(allocator),
          rebase(allocator), session(allocator), reason(allocator) {
        prepared = Prepare();
    }

    ~Fixture() {
        if (world) {
            CHECK(world->Shutdown().IsOk());
            if (session.BoundWorld() == world.Get()) {
                CHECK(session.EndWorld(*world).IsOk());
            }

            world.Reset();
        }

        CHECK(session.Close().IsOk());
        CHECK(modules.Unregister().IsOk());
    }

    bool Prepare() noexcept {
        if (!RegisterWorldTypes(modules) || !RegisterScriptWorldTypes(modules)) {
            return FailWith("register", "World types");
        }

        if (!ExpandSchema(types, Span<const NamedTypeId>(), SchemaText, schema)) {
            return FailWith("schema", schema.View());
        }

        v1 = first.Build(schema.View(), ProgramV1, "Main.spark", Manifest);
        rebased = rebase.Build(schema.View(), ProgramRebase, "Main.spark", RebaseManifest);
        if (v1 == nullptr) {
            return FailWith("compile", first.FirstDiagnostic());
        }

        if (rebased == nullptr) {
            return FailWith("compile", rebase.FirstDiagnostic());
        }

        return session.AddModule(*v1, reason) || FailWith("module", reason.View());
    }

    bool Open() noexcept {
        return OpenWith(ScriptOnly);
    }

    bool OpenWith(Span<const WorldSubsystemType> subsystems) noexcept {
        return MakeWorld(subsystems) && Begin();
    }

    // Walker 하나가 든 Level을 body에 인코딩한 뒤 시작한다. 시작한 World에서 만든 Actor는 저장하지
    // 않는 실행 중 목록에 들어가고, 스크립트 클래스는 session이 묶인 이 World에서만 만들 수 있다.
    bool OpenWithBody(Span<const WorldSubsystemType> subsystems,
                      LevelBodyEncodeResult& body) noexcept {
        return MakeWorld(subsystems) && (EncodeWalker(body) || FailWith("world", "encode")) &&
               Begin();
    }

    bool EncodeWalker(LevelBodyEncodeResult& body) noexcept {
        auto level = world->CreateLevel("Source");
        if (!level) {
            return false;
        }

        SpawnParams params;
        params.level = level.Value();
        return world->SpawnActor(WalkerType, params) &&
               EncodeLevelBody(allocator, world->Objects(), types, world->Access(), level.Value(),
                               LevelSaveConfig::Editor, body) &&
               body.actorCount == 1 && world->DestroyLevel(level.Value()) && world->Settle();
    }

    // body를 읽어 편입할 수 있게 준비한다.
    Result<PreparedLevel> PrepareBody(const LevelBodyEncodeResult& body,
                                      LevelAdoptOptions&& adopt) noexcept {
        WorldBodyLoadOptions load;
        load.configuration = ClassDefaultsConfiguration::Editor;
        auto stage = BeginLevelBody(
            allocator, world->Objects(), types, world->Access(), body.bytes.View(),
            WorldBodyTables{body.description.types.View(), body.description.subobjects.View()},
            load);
        if (!stage) {
            return Result<PreparedLevel>::Failure(stage.Error());
        }

        if (auto valid = ValidateWorldBody(*stage.Value()); !valid) {
            return Result<PreparedLevel>::Failure(valid.Error());
        }

        return PrepareLevelBody(allocator, *world, *stage.Value(), Move(adopt));
    }

    bool MakeWorld(Span<const WorldSubsystemType> subsystems) noexcept {
        WorldDesc desc;
        desc.name = "Regeneration";
        desc.context = {0x5245474eull, 1};
        desc.timeStep = {Frame, 0.25, 8};
        desc.subsystems = subsystems;
        desc.outerSubsystems = {&FindSession, &session};
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!created) {
            return FailWith("world", "create");
        }

        world = Move(created.Value());
        return static_cast<bool>(world->Initialize()) || FailWith("world", "initialize");
    }

    bool Begin() noexcept {
        return static_cast<bool>(world->BeginPlay()) || FailWith("world", "start");
    }

    bool Tick() noexcept {
        return static_cast<bool>(world->Tick(Frame)) || FailWith("world", "tick");
    }

    bool RequestRebase() noexcept {
        const sparks::BytecodeModule* const program[] = {rebased};
        return static_cast<bool>(
                   session.RequestReload(program, sparks::VmReloadExecutions::Cancel)) ||
               FailWith("reload", "request");
    }

    int64 Int(ObjectHandle object, Guid id) noexcept {
        FieldValue value(allocator);
        const PathStep step{id};
        auto read = PathRead(world->Objects(), world->Access(), object,
                             PropertyPath{Span<const PathStep>(&step, 1)}, value);
        return read ? value.signedInteger : -1;
    }

    ObjectHandle Ref(ObjectHandle object, Guid id) noexcept {
        FieldValue value(allocator);
        const PathStep step{id};
        auto read = PathRead(world->Objects(), world->Access(), object,
                             PropertyPath{Span<const PathStep>(&step, 1)}, value);
        return read ? value.reference : ObjectHandle{};
    }

    bool WriteInt(ObjectHandle object, Guid id, int64 number) noexcept {
        FieldValue value(allocator);
        value.kind = ValueKind::Int64;
        value.signedInteger = number;
        const PathStep step{id};
        return static_cast<bool>(PathWrite(world->Objects(), world->Access(), object,
                                           PropertyPath{Span<const PathStep>(&step, 1)}, value)) ||
               FailWith("write", "int");
    }

    bool WriteRef(ObjectHandle object, Guid id, ObjectHandle target) noexcept {
        FieldValue value(allocator);
        value.kind = ValueKind::WeakObjectReference;
        value.reference = target;
        const PathStep step{id};
        return static_cast<bool>(PathWrite(world->Objects(), world->Access(), object,
                                           PropertyPath{Span<const PathStep>(&step, 1)}, value)) ||
               FailWith("write", "reference");
    }

    bool WriteClass(ObjectHandle object, Guid id, TypeId type) noexcept {
        FieldValue value(allocator);
        value.kind = ValueKind::ClassReference;
        value.guid = type;
        const PathStep step{id};
        return static_cast<bool>(PathWrite(world->Objects(), world->Access(), object,
                                           PropertyPath{Span<const PathStep>(&step, 1)}, value)) ||
               FailWith("write", "class");
    }

    ObjectHandle Owner(ObjectHandle actor) noexcept {
        auto read = world->With<Actor>(actor, [](Actor& value) noexcept { return value.Owner(); });
        return read ? read.Value() : ObjectHandle{};
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    StringBuilder<1024> schema;
    Compiled first;
    Compiled rebase;
    const sparks::BytecodeModule* v1 = nullptr;
    const sparks::BytecodeModule* rebased = nullptr;
    ScriptSession session;
    UniquePtr<World> world;
    StringBuilder<256> reason;
    bool prepared = false;
};

} // namespace

// 기반 변경 reload가 프레임 끝에 Walker·Runner Actor를 같은 Entity의 새 Actor로 바꾼다: 쓴 필드는
// 그대로(새 기반 필드는 기본값), owner는 옮기고, Walker 사이 참조와 Watcher의 참조는 새 Actor를
// 가리킨다. 다음 프레임에 Start가 다시 돌고 Tick이 이어진다.
TEST(ScriptWorld_RegenerationRebasesActors) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Open());
    World& world = *fixture.world;
    auto holder = world.SpawnActor<Actor>();
    auto first = world.SpawnActor(WalkerType);
    auto second = world.SpawnActor(WalkerType);
    auto runner = world.SpawnActor(RunnerType);
    auto watcher = world.SpawnActor(WatcherType);
    REQUIRE(holder && first && second && runner && watcher);
    REQUIRE(world.With<Actor>(
        first.Value(), [&](Actor& value) noexcept { return value.SetOwner(holder.Value()); }));
    REQUIRE(fixture.WriteRef(first.Value(), BuddyId, second.Value()));
    REQUIRE(fixture.WriteRef(watcher.Value(), TargetId, first.Value()));
    const Guid firstEntity = world.GetEntityId(first.Value());
    const Guid secondEntity = world.GetEntityId(second.Value());
    const Guid runnerEntity = world.GetEntityId(runner.Value());
    REQUIRE(fixture.Tick());
    CHECK(fixture.Int(first.Value(), StartsId) == 1);
    CHECK(fixture.Int(first.Value(), StepsId) == 1);

    REQUIRE(fixture.RequestRebase());
    REQUIRE(fixture.Tick());
    const ScriptSessionReload& result = fixture.session.LastReload();
    REQUIRE(result.error == ErrorCode::None);
    CHECK(result.report.regenerated == 3);
    CHECK(result.report.regenerationLost == 0);
    // 쓴 필드: first Steps·Starts·Buddy, second·runner Steps·Starts.
    CHECK(result.report.regenerationValues.moved == 7);
    CHECK(result.report.regenerationValues.lost == 0);

    const ObjectHandle newFirst = world.FindActorByEntityId(firstEntity);
    const ObjectHandle newSecond = world.FindActorByEntityId(secondEntity);
    const ObjectHandle newRunner = world.FindActorByEntityId(runnerEntity);
    REQUIRE(!newFirst.IsNull() && !newSecond.IsNull() && !newRunner.IsNull());
    CHECK(newFirst != first.Value());
    CHECK(newSecond != second.Value());
    CHECK(newRunner != runner.Value());
    CHECK(fixture.Int(newFirst, StepsId) == 2);
    CHECK(fixture.Int(newFirst, StartsId) == 1);
    CHECK(fixture.Int(newFirst, LevelId) == 7);
    CHECK(fixture.Int(newRunner, StepsId) == 2);
    CHECK(fixture.Owner(newFirst) == holder.Value());
    CHECK(fixture.Ref(newFirst, BuddyId) == newSecond);
    CHECK(fixture.Ref(watcher.Value(), TargetId) == newFirst);

    REQUIRE(fixture.Tick());
    CHECK(fixture.Int(newFirst, StartsId) == 2);
    CHECK(fixture.Int(newFirst, StepsId) == 3);
    CHECK(fixture.Int(newRunner, StartsId) == 2);
    CHECK(!logs.Contains("was lost while it was regenerated"));
}

// 부모와 자식 Actor가 함께 재생성되면 새 자식은 새 부모가 만든 하나뿐이다(EngineRuntime 47.4절).
TEST(ScriptWorld_RegenerationLetsTheParentMakeItsChildActor) {
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Open());
    World& world = *fixture.world;
    auto walker = world.SpawnActor(WalkerType);
    REQUIRE(walker);
    const Guid entity = world.GetEntityId(walker.Value());
    auto mount = world.AddComponent<ChildActorComponent>(walker.Value());
    REQUIRE(mount);
    REQUIRE(world.With<ChildActorComponent>(mount.Value(), [](ChildActorComponent& value) noexcept {
        return value.SetChildActorClass(ClassRef<Actor>(RunnerType));
    }));
    const ObjectHandle oldChild = world.ChildActorOf(mount.Value());
    REQUIRE(!oldChild.IsNull());
    REQUIRE(fixture.Tick());

    REQUIRE(fixture.RequestRebase());
    REQUIRE(fixture.Tick());
    const ScriptSessionReload& result = fixture.session.LastReload();
    REQUIRE(result.error == ErrorCode::None);
    CHECK(result.report.regenerated == 1);
    CHECK(result.report.regenerationLost == 0);
    const ObjectHandle fresh = world.FindActorByEntityId(entity);
    REQUIRE(!fresh.IsNull() && fresh != walker.Value());
    CHECK(!world.HasActor(oldChild));
    Array<ObjectHandle> children(fixture.allocator);
    REQUIRE(world.CollectChildActors(fresh, true, children));
    REQUIRE(children.Size() == 1);
    CHECK(children[0] != oldChild);
    uint32 runners = 0;
    REQUIRE(world.With<Level>(world.PersistentLevel(), [&](Level& level) noexcept {
        for (const ObjectHandle actor : level.SpawnedActors()) {
            auto type = world.Objects().AcquireType(world.Access(), actor);
            runners += type && type.Value().Id() == RunnerType ? 1 : 0;
        }
    }));
    CHECK(runners == 1);
}

// 서버에서 받은 자식은 새 부모가 만들지 않는다. 함께 재생성되면 새 자식이 새 부모에 이어진다.
TEST(ScriptWorld_RegenerationKeepsAReceivedChildActor) {
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Open());
    World& world = *fixture.world;
    world.SetHasAuthority(false);
    auto walker = world.SpawnActor(WalkerType);
    REQUIRE(walker);
    const Guid entity = world.GetEntityId(walker.Value());
    auto mount = world.AddComponent<ChildActorComponent>(walker.Value());
    REQUIRE(mount);
    auto runner = world.SpawnReceivedChildActor(mount.Value(), RunnerType, SpawnParams{});
    REQUIRE(runner && world.MarkActorReceived(runner.Value()));
    REQUIRE(world.FinishSpawning(runner.Value()));
    const Guid childEntity = world.GetEntityId(runner.Value());
    REQUIRE(fixture.Tick());

    REQUIRE(fixture.RequestRebase());
    REQUIRE(fixture.Tick());
    const ScriptSessionReload& result = fixture.session.LastReload();
    REQUIRE(result.error == ErrorCode::None);
    CHECK(result.report.regenerated == 2);
    CHECK(result.report.regenerationLost == 0);
    const ObjectHandle fresh = world.FindActorByEntityId(entity);
    const ObjectHandle child = world.FindActorByEntityId(childEntity);
    REQUIRE(!fresh.IsNull() && !child.IsNull());
    CHECK(fresh != walker.Value() && child != runner.Value());
    CHECK(world.ParentActorOf(child) == fresh);
    CHECK(world.IsReceivedChildActor(child));
}

// 종료 hook(Disable)이 바뀐 클래스 객체를 만들려 하면 생성이 실패하고(Busy — Warning 로그, hook은
// 결과가 없다) reload는 이어진다: 같은 Entity의 새 Actor가 새 revision으로 돈다. 바뀌지 않은 클래스
// (Watcher)는 종료 중에도 만들 수 있다.
TEST(ScriptWorld_RegenerationRefusesSpawnWhileEnding) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Open());
    World& world = *fixture.world;
    auto walker = world.SpawnActor(WalkerType);
    auto other = world.SpawnActor(WalkerType);
    REQUIRE(walker && other);
    REQUIRE(fixture.WriteClass(walker.Value(), SpawnId, WalkerType));
    REQUIRE(fixture.WriteClass(other.Value(), SpawnId, WatcherType));
    const Guid entity = world.GetEntityId(walker.Value());
    const Guid otherEntity = world.GetEntityId(other.Value());
    REQUIRE(fixture.Tick());

    REQUIRE(fixture.RequestRebase());
    REQUIRE(fixture.Tick());
    const ScriptSessionReload& result = fixture.session.LastReload();
    REQUIRE(result.error == ErrorCode::None);
    CHECK(result.report.regenerated == 2);
    CHECK(result.report.regenerationLost == 0);
    CHECK(logs.Contains("cannot be made while objects of changed Sparks classes are ended for a "
                        "reload"));
    CHECK(!logs.Contains("Watcher cannot be made"));
    const ObjectHandle fresh = world.FindActorByEntityId(entity);
    const ObjectHandle otherFresh = world.FindActorByEntityId(otherEntity);
    REQUIRE(!fresh.IsNull() && !otherFresh.IsNull());
    CHECK(fresh != walker.Value());
    CHECK(fixture.Int(fresh, StepsId) == 2);
    CHECK(fixture.Int(fresh, LevelId) == 7); // 새 revision
    CHECK(fixture.Ref(fresh, BuddyId).IsNull());
    // 값 보관은 종료 앞이라 종료 hook이 쓴 Buddy(만든 Watcher)는 새 Actor로 가지 않는다.
    CHECK(fixture.Ref(otherFresh, BuddyId).IsNull());

    REQUIRE(fixture.Tick());
    CHECK(fixture.Int(fresh, StepsId) == 3);
    CHECK(fixture.Int(fresh, StartsId) == 2);
}

// 새 revision의 Awake fault(생성 끝 실패)는 그 Actor만 잃는다: 같은 묶음의 다른 Actor는 새
// Actor로 이어지고 보고는 잃은 수 1, Error 로그다. 잃은 Actor를 가리키던 참조는 끝난 객체다
// (30장 32.46절 c4d-D5·32.68절).
namespace {

// 묶음을 모두 잃을 때 World 장부 밖 handle listener가 본 것이다(32장 32.80절 c6c-D5).
struct LostRemapSeen {
    World* world = nullptr;
    ObjectHandle old;
    uint32 calls = 0;
    bool ended = false;
};

uint32 LostRemapObserve(void* owner, ActorRegenerationRemap remap, void* user) noexcept {
    auto& seen = *static_cast<LostRemapSeen*>(owner);
    ++seen.calls;
    static_cast<void>(remap);
    static_cast<void>(user);
    seen.ended = seen.world->IsEndedForRegeneration(seen.old);
    return 0;
}

} // namespace

// 묶음의 item을 모두 잃어도(regenerated 0) 장부 밖 handle listener가 한 번 불리고 그 안에서 옛
// Walker가 끝난 객체다(c6b 리뷰 must 1 — 32.80절 c6c-D5). Awake fault는 옮긴 뒤의 생성 끝 실패라
// remap은 버려질 새 Walker를 준다(c6b-D6 한계). 짝 0개(옮기기 전 잃음)는 할당 실패 전수가 센다.
// 결과는 pairs 비었음·ended {옛 Walker, 그 기본 root}다.
TEST(ScriptWorld_RegenerationRemapsWhenAllLost) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Open());
    World& world = *fixture.world;
    auto fragile = world.SpawnActor(WalkerType);
    REQUIRE(fragile);
    REQUIRE(fixture.WriteInt(fragile.Value(), FragileId, 1));
    REQUIRE(fixture.Tick());
    LostRemapSeen seen;
    seen.world = &world;
    seen.old = fragile.Value();
    REQUIRE(world.AddRegenerationHandleListener(&LostRemapObserve, &seen));

    REQUIRE(fixture.RequestRebase());
    REQUIRE(fixture.Tick());
    const ScriptSessionReload& result = fixture.session.LastReload();
    REQUIRE(result.error == ErrorCode::None);
    CHECK(result.report.regenerated == 0);
    CHECK(result.report.regenerationLost == 1);
    CHECK(seen.calls == 1);
    CHECK(seen.ended);
    CHECK(result.regeneration.pairs.IsEmpty());
    REQUIRE(result.regeneration.ended.Size() == 2);
    CHECK(result.regeneration.ended[0] == fragile.Value());
    // 표는 listener 뒤에 비었다.
    CHECK(!world.IsEndedForRegeneration(fragile.Value()));
    REQUIRE(world.RemoveRegenerationHandleListener(&LostRemapObserve, &seen));
}

namespace {

// World 장부 밖에서 준비만 한 Level이다. release면 재생성 준비 알림에서 놓는다.
struct UnadoptedLevel {
    static bool Release(void* owner, World&) noexcept {
        UnadoptedLevel& self = *static_cast<UnadoptedLevel*>(owner);
        ++self.calls;
        if (!self.release || !self.prepared.IsValid()) {
            return false;
        }

        self.Drop();
        return true;
    }

    // body(Fixture::OpenWithBody)를 편입 없이 읽는다.
    bool Load(Fixture& fixture, const LevelBodyEncodeResult& body) noexcept {
        auto loaded = fixture.PrepareBody(body, LevelAdoptOptions{});
        if (!loaded) {
            return false;
        }

        prepared = Move(loaded.Value());
        return prepared.IsValid();
    }

    void Drop() noexcept {
        [[maybe_unused]] const PreparedLevel dropped(Move(prepared));
    }

    PreparedLevel prepared;
    bool release = false;
    uint32 calls = 0;
};

// Walker 하나가 든 셀 하나를 스트리밍하는 맵이다. 제공자와 셀 공급을 함께 맡는다.
struct ScriptCellMap final : public IStreamingSourceProvider {
    static constexpr AssetId Map{Guid{0x53574d4150ull, 1}};

    // 준비를 건 그 프레임에 셀 본문을 새로 읽어 준다.
    class Source final : public StreamingCellSource {
    public:
        explicit Source(ScriptCellMap& map) noexcept : map_(map) {
        }

        Result<Array<StreamingCellInfo>> MakeCells(Allocator& allocator) noexcept override {
            Array<StreamingCellInfo> cells(allocator);
            StreamingCellInfo cell(allocator);
            if (!cell.name.TryAppend("scripted")) {
                return Result<Array<StreamingCellInfo>>::Failure(ErrorCode::OutOfMemory);
            }

            cell.cellBounds = Box<double>(Vec3d(0.0, 0.0, 0.0), Vec3d(100.0, 100.0, 100.0));
            cell.contentBounds = cell.cellBounds;
            if (!cells.TryPushBack(Move(cell))) {
                return Result<Array<StreamingCellInfo>>::Failure(ErrorCode::OutOfMemory);
            }

            return Result<Array<StreamingCellInfo>>::Success(Move(cells));
        }

        Result<Array<WorldLayerType>> MakeLayerTypes(Allocator& allocator) noexcept override {
            return Result<Array<WorldLayerType>>::Success(Array<WorldLayerType>(allocator));
        }

        Result<void> StartPrepare(uint32, LoadPriority) noexcept override {
            ++map_.starts;
            pending_ = true;
            return Result<void>::Success();
        }

        void SetPreparePriority(uint32, LoadPriority) noexcept override {
        }

        void CancelPrepare(uint32) noexcept override {
            pending_ = false;
        }

        bool TakePrepared(uint32 cell, Result<PreparedLevel>& out) noexcept override {
            if (!pending_) {
                return false;
            }

            pending_ = false;
            LevelAdoptOptions adopt;
            adopt.levelAsset = Map;
            adopt.streamingCell = static_cast<int32>(cell);
            out = map_.fixture.PrepareBody(map_.cellBody, Move(adopt));
            return true;
        }

        // 본문은 TakePrepared가 읽으므로 걸린 준비는 늘 끝난 것과 같다.
        Result<void> FinishPrepare(uint32) noexcept override {
            return pending_ ? Result<void>::Success() : Result<void>::Failure(ErrorCode::NotFound);
        }

        void SetPrepareBudget(uint64) noexcept override {
        }

        uint64 LastPrepareNanoseconds() const noexcept override {
            return 0;
        }

    private:
        ScriptCellMap& map_;
        bool pending_ = false;
    };

    ScriptCellMap(Fixture& owner, const LevelBodyEncodeResult& cell) noexcept
        : fixture(owner), mapBody(owner.allocator), cellBody(cell) {
    }

    // 맵을 인코딩해 주 Level로 연다.
    bool Open() noexcept {
        streaming = fixture.world->GetSubsystem<WorldStreamingSubsystem>();
        if (streaming == nullptr || !EncodeMap() ||
            !fixture.world->AddStreamingSourceProvider(*this)) {
            return false;
        }

        auto source = UniquePtr<Source>::TryMake(fixture.allocator, *this);
        if (!source ||
            !streaming->UseCellSource(UniquePtr<StreamingCellSource>(Move(source.Value())))) {
            return false;
        }

        LevelAdoptOptions adopt;
        adopt.levelAsset = Map;
        adopt.main = true;
        auto prepared = fixture.PrepareBody(mapBody, Move(adopt));
        return prepared && AdoptPreparedLevel(*fixture.world, Move(prepared.Value())).IsOk();
    }

    // WorldSettings는 편집 World가 새 Level에 만든다.
    bool EncodeMap() noexcept {
        WorldDesc desc;
        desc.name = "MapSource";
        desc.kind = WorldKind::Editor;
        desc.context = {0x53574d4150ull, 2};
        desc.timeStep = {Frame, 0.25, 8};
        auto made =
            UniquePtr<World>::TryMake(fixture.allocator, fixture.allocator, fixture.types, desc);
        if (!made || !made.Value()->Initialize()) {
            return false;
        }

        World& editor = *made.Value();
        auto level = editor.CreateLevel("Source");
        const bool encoded =
            level &&
            editor.With<WorldSettings>(
                editor.LevelWorldSettings(level.Value()),
                [](WorldSettings& settings) noexcept { settings.streaming.enabled = true; }) &&
            EncodeLevelBody(fixture.allocator, editor.Objects(), fixture.types, editor.Access(),
                            level.Value(), LevelSaveConfig::Editor, mapBody);
        return editor.Shutdown().IsOk() && encoded;
    }

    Result<void> AppendStreamingSources(Array<StreamingSource>& out) const noexcept override {
        StreamingSource source(out.GetAllocator());
        source.targetState = targetState;
        return out.TryPushBack(Move(source));
    }

    ObjectHandle StreamingSourceOwner() const noexcept override {
        return {};
    }

    // 셀 Level의 Actor다(편입하지 않았으면 null).
    ObjectHandle CellActor() noexcept {
        ObjectHandle actor{};
        (void)fixture.world->With<Level>(streaming->CellLevel(0), [&](Level& level) noexcept {
            for (const ObjectHandle each : level.Actors()) {
                actor = each;
            }
        });
        return actor;
    }

    Fixture& fixture;
    LevelBodyEncodeResult mapBody;
    const LevelBodyEncodeResult& cellBody;
    WorldStreamingSubsystem* streaming = nullptr;
    StreamingSourceTargetState targetState = StreamingSourceTargetState::Loaded;
    uint32 starts = 0;
};

} // namespace

// 재생성은 World 장부 밖의 스크립트 객체를 옮기지 못해 reload를 거부한다. 준비 알림에서 그 객체를
// 놓으면 적용된다(Docs/Design/WorldStreaming 4.6절).
TEST(ScriptWorld_RegenerationReleasesPreparedObjects) {
    for (const bool release : {false, true}) {
        Logs logs;
        Fixture fixture;
        REQUIRE(fixture.prepared);
        LevelBodyEncodeResult body(fixture.allocator);
        REQUIRE(fixture.OpenWithBody(ScriptOnly, body));
        World& world = *fixture.world;
        auto walker = world.SpawnActor(WalkerType);
        REQUIRE(walker);
        UnadoptedLevel level;
        level.release = release;
        REQUIRE(level.Load(fixture, body));
        REQUIRE(world.AddRegenerationPrepareListener(&UnadoptedLevel::Release, &level));
        REQUIRE(fixture.RequestRebase());
        REQUIRE(fixture.Tick());
        CHECK(level.calls == 1);
        const ScriptSessionReload& result = fixture.session.LastReload();
        CHECK(result.error == (release ? ErrorCode::None : ErrorCode::Unsupported));
        CHECK(result.report.regenerated == (release ? 1u : 0u));
        REQUIRE(world.RemoveRegenerationPrepareListener(&UnadoptedLevel::Release, &level));
        CHECK(level.prepared.IsValid() == !release);
    }
}

// 스크립트 Actor가 든 셀이 준비만 된 채여도 reload가 적용되고, 셀은 새 클래스로 다시 준비해
// 편입한다. 다른 객체 때문에 거부된 reload 뒤에도 셀을 다시 준비한다(Docs/Design/WorldStreaming
// 4.6절).
TEST(ScriptWorld_RegenerationReloadsStreamedCell) {
    for (const bool rejected : {false, true}) {
        Logs logs;
        Fixture fixture;
        REQUIRE(fixture.prepared);
        const WorldSubsystemType subsystems[] = {ScriptWorldSubsystem::Type(), LevelLoader::Type(),
                                                 WorldStreamingSubsystem::Type()};
        LevelBodyEncodeResult cell(fixture.allocator);
        REQUIRE(fixture.OpenWithBody(subsystems, cell));
        World& world = *fixture.world;
        auto walker = world.SpawnActor(WalkerType);
        REQUIRE(walker);
        UnadoptedLevel blocker;
        REQUIRE(!rejected || blocker.Load(fixture, cell));
        ScriptCellMap map(fixture, cell);
        REQUIRE(map.Open());
        REQUIRE(fixture.Tick());
        REQUIRE(map.streaming->CellState(0) == StreamingCellState::Loaded);
        CHECK(map.starts == 1);

        REQUIRE(fixture.RequestRebase());
        REQUIRE(fixture.Tick());
        const ScriptSessionReload& result = fixture.session.LastReload();
        CHECK(result.error == (rejected ? ErrorCode::Unsupported : ErrorCode::None));
        CHECK(result.report.regenerated == (rejected ? 0u : 1u));
        // 셀 진행은 같은 프레임의 reload 뒤라 버린 셀을 그 프레임에 다시 준비한다.
        CHECK(map.streaming->Stats().droppedCells == 1);
        CHECK(map.starts == 2);
        CHECK(map.streaming->CellState(0) == StreamingCellState::Loaded);

        REQUIRE(fixture.Tick());
        CHECK(map.streaming->CellState(0) == StreamingCellState::Loaded);
        CHECK(map.starts == 2);
        map.targetState = StreamingSourceTargetState::Activated;
        REQUIRE(fixture.Tick());
        REQUIRE(map.streaming->CellState(0) == StreamingCellState::Activated);
        const ObjectHandle actor = map.CellActor();
        REQUIRE(!actor.IsNull());
        // 새 revision의 Base.Level이다. 거부됐으면 그 필드가 없다.
        CHECK(fixture.Int(actor, LevelId) == (rejected ? -1 : 7));
        REQUIRE(world.RemoveStreamingSourceProvider(map));
    }
}

// 처리기가 나중이라 한 객체는 묶음의 다른 객체가 모두 끝난 뒤에 끝난다(Docs/Design/ScriptRuntime/
// 42-LS3.ko.md ls3-D4). 기록 처리기가 처음 판정을 묻는 객체(묶음의 첫 항목)를 나중으로 두므로 묶음
// 순서와 관계없이 두 번 돌기가 없으면 그 객체가 먼저 끝나 실패한다. LevelScript가 아닌 Actor의
// World 판정은 거짓이다.
TEST(ScriptWorld_RegenerationFinishesMarkedLast) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Open());
    World& world = *fixture.world;
    auto first = world.SpawnActor(WalkerType);
    auto second = world.SpawnActor(WalkerType);
    auto runner = world.SpawnActor(RunnerType);
    REQUIRE(first && second && runner);
    REQUIRE(fixture.Tick());
    ScriptRuntime* const runtime = fixture.session.Runtime();
    REQUIRE(runtime != nullptr);
    REQUIRE(runtime->RegenerationHandler() != nullptr);
    RecordingRegeneration recording(fixture.allocator, *runtime->RegenerationHandler(), true);
    runtime->SetRegenerationHandler(&recording);
    const bool reloaded = fixture.RequestRebase() && fixture.Tick();
    runtime->SetRegenerationHandler(&recording.Inner());
    REQUIRE(reloaded);

    const ScriptSessionReload& result = fixture.session.LastReload();
    REQUIRE(result.error == ErrorCode::None);
    CHECK(result.report.regenerated == 3);
    REQUIRE(recording.Asked().Size() == 3);
    REQUIRE(recording.Finished().Size() == 3);
    CHECK(recording.Finished()[2] == recording.Asked()[0]);
    CHECK(recording.Finished()[0] != recording.Asked()[0]);
    CHECK(!recording.Answers()[1]); // Walker·Runner는 LevelScript가 아니다
    CHECK(!recording.Answers()[2]);
}

TEST(ScriptWorld_RegenerationIsolatesAwakeFault) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Open());
    World& world = *fixture.world;
    auto fragile = world.SpawnActor(WalkerType);
    auto sturdy = world.SpawnActor(WalkerType);
    auto watcher = world.SpawnActor(WatcherType);
    REQUIRE(fragile && sturdy && watcher);
    REQUIRE(fixture.WriteInt(fragile.Value(), FragileId, 1));
    REQUIRE(fixture.WriteRef(watcher.Value(), TargetId, fragile.Value()));
    // native handle(owner)로도 가리킨다(c5d-D3 경로 — 32.70절).
    auto rider = world.SpawnActor<Actor>();
    REQUIRE(rider);
    const ObjectHandle fragileActor = fragile.Value();
    REQUIRE(world.With<Actor>(rider.Value(), [fragileActor](Actor& actor) noexcept {
        return actor.SetOwner(fragileActor);
    }));
    const Guid fragileEntity = world.GetEntityId(fragile.Value());
    const Guid sturdyEntity = world.GetEntityId(sturdy.Value());
    REQUIRE(fixture.Tick());

    REQUIRE(fixture.RequestRebase());
    REQUIRE(fixture.Tick());
    const ScriptSessionReload& result = fixture.session.LastReload();
    REQUIRE(result.error == ErrorCode::None);
    CHECK(result.report.regenerated == 1);
    CHECK(result.report.regenerationLost == 1);
    CHECK(logs.Contains("was lost while it was regenerated"));
    CHECK(world.FindActorByEntityId(fragileEntity).IsNull());
    const ObjectHandle fresh = world.FindActorByEntityId(sturdyEntity);
    REQUIRE(!fresh.IsNull());
    // 재생성 결과(32.80절 c6c-D1): 잃은 Walker는 ended에만, 살아남은 Walker는 쌍이다(둘 다 뒤에
    // 기본 root가 따른다).
    REQUIRE(result.regeneration.pairs.Size() == 2);
    CHECK(result.regeneration.pairs[0].old == sturdy.Value());
    CHECK(result.regeneration.pairs[0].fresh == fresh);
    REQUIRE(result.regeneration.ended.Size() == 2);
    CHECK(result.regeneration.ended[0] == fragile.Value());
    CHECK(fixture.Int(fresh, LevelId) == 7);
    CHECK(fixture.Int(fresh, StepsId) == 2);

    // 정리된 새 Actor의 파괴는 프레임 끝에 끝난다 — 다음 Tick 뒤 Target은 산 Actor가 아니다.
    REQUIRE(fixture.Tick());
    const ObjectHandle target = fixture.Ref(watcher.Value(), TargetId);
    CHECK(!world.With<Actor>(target, [](Actor&) noexcept {}));
    auto owner =
        world.With<Actor>(rider.Value(), [](Actor& actor) noexcept { return actor.Owner(); });
    REQUIRE(owner);
    CHECK(!world.With<Actor>(owner.Value(), [](Actor&) noexcept {}));
    CHECK(fixture.Int(fresh, StepsId) == 3);
}

// 부모 component의 Actor도 함께 재생성되면 새 Walker root가 새 부모 root의 같은 소켓·상대 위치에
// 붙고 새 부모 root는 옛 자리에 놓인다. 만든 순서(부모 먼저·자식 먼저)와 상관없다(31장 32.70절
// c5e3·32.71절).
TEST(ScriptWorld_RegenerationKeepsAttachmentWhenParentRegenerates) {
    for (const bool childFirst : {false, true}) {
        Logs logs;
        Fixture fixture;
        REQUIRE(fixture.prepared);
        REQUIRE(fixture.Open());
        World& world = *fixture.world;
        auto first = world.SpawnActor(WalkerType);
        auto second = world.SpawnActor(WalkerType);
        REQUIRE(first && second);
        const ObjectHandle holder = childFirst ? second.Value() : first.Value();
        const ObjectHandle walker = childFirst ? first.Value() : second.Value();
        auto holderRoot = world.AddComponent<SceneComponent>(holder);
        auto walkerRoot = world.AddComponent<SceneComponent>(walker);
        REQUIRE(holderRoot && walkerRoot);
        const ObjectHandle holderScene = holderRoot.Value();
        const ObjectHandle walkerScene = walkerRoot.Value();
        REQUIRE(world.With<Actor>(holder, [holderScene](Actor& actor) noexcept {
            return actor.SetRootComponent(holderScene);
        }));
        REQUIRE(world.With<Actor>(walker, [walkerScene](Actor& actor) noexcept {
            return actor.SetRootComponent(walkerScene);
        }));
        REQUIRE(world.With<SceneComponent>(holderScene, [](SceneComponent& scene) noexcept {
            return scene.SetRelativeLocation(Vec3d(10.0, 0.0, 0.0));
        }));
        REQUIRE(
            world.With<SceneComponent>(walkerScene, [holderScene](SceneComponent& scene) noexcept {
                if (auto attached = scene.AttachTo(
                        holderScene, AttachmentRules::KeepRelativeTransform(), "Seat");
                    !attached) {
                    return attached;
                }

                return scene.SetRelativeLocation(Vec3d(0.0, 0.0, 5.0));
            }));
        const Guid holderEntity = world.GetEntityId(holder);
        const Guid walkerEntity = world.GetEntityId(walker);
        REQUIRE(fixture.Tick());

        REQUIRE(fixture.RequestRebase());
        REQUIRE(fixture.Tick());
        const ScriptSessionReload& result = fixture.session.LastReload();
        REQUIRE(result.error == ErrorCode::None);
        CHECK(result.report.regenerated == 2);
        // Actor마다 실행 중 더한 root와 기본 root다.
        CHECK(result.report.regeneratedParts == 4);
        const ObjectHandle freshHolder = world.FindActorByEntityId(holderEntity);
        const ObjectHandle freshWalker = world.FindActorByEntityId(walkerEntity);
        REQUIRE(!freshHolder.IsNull() && !freshWalker.IsNull());
        auto holderNew = world.With<Actor>(
            freshHolder, [](Actor& actor) noexcept { return actor.RootComponent(); });
        auto walkerNew = world.With<Actor>(
            freshWalker, [](Actor& actor) noexcept { return actor.RootComponent(); });
        REQUIRE(holderNew && walkerNew && !holderNew.Value().IsNull());
        CHECK(holderNew.Value() != holderScene);
        auto holderPlaced =
            world.With<SceneComponent>(holderNew.Value(), [](SceneComponent& scene) noexcept {
                return scene.Parent().IsNull() &&
                       scene.RelativeTransform().translation.Equals(Vec3d(10.0, 0.0, 0.0), 1.0e-9);
            });
        CHECK(holderPlaced && holderPlaced.Value());
        const ObjectHandle newParent = holderNew.Value();
        auto placed = world.With<SceneComponent>(
            walkerNew.Value(), [newParent](SceneComponent& scene) noexcept {
                return scene.Parent() == newParent &&
                       scene.AttachSocketName() == StringView("Seat") &&
                       scene.RelativeTransform().translation.Equals(Vec3d(0.0, 0.0, 5.0), 1.0e-9);
            });
        CHECK(placed && placed.Value());
        CHECK(!logs.Contains("was lost while it was regenerated"));
    }
}

// 다른 Actor의 component에 붙은 Walker(실행 중 root)를 재생성하면 새 Walker의 새 root가 같은 부모·
// 상대 위치에 붙는다(30장 32.46절 남은 시험 — 부모 부착 유지, 32.62절 실행 중 부분).
TEST(ScriptWorld_RegenerationKeepsParentAttachment) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Open());
    World& world = *fixture.world;
    auto holder = world.SpawnActor<Actor>();
    auto walker = world.SpawnActor(WalkerType);
    REQUIRE(holder && walker);
    auto holderRoot = world.AddComponent<SceneComponent>(holder.Value());
    auto walkerRoot = world.AddComponent<SceneComponent>(walker.Value());
    REQUIRE(holderRoot && walkerRoot);
    const ObjectHandle holderScene = holderRoot.Value();
    const ObjectHandle walkerScene = walkerRoot.Value();
    REQUIRE(world.With<Actor>(holder.Value(), [holderScene](Actor& actor) noexcept {
        return actor.SetRootComponent(holderScene);
    }));
    REQUIRE(world.With<Actor>(walker.Value(), [walkerScene](Actor& actor) noexcept {
        return actor.SetRootComponent(walkerScene);
    }));
    REQUIRE(world.With<SceneComponent>(walkerScene, [holderScene](SceneComponent& scene) noexcept {
        if (auto attached =
                scene.AttachTo(holderScene, AttachmentRules::KeepRelativeTransform(), "Seat");
            !attached) {
            return attached;
        }

        return scene.SetRelativeLocation(Vec3d(0.0, 0.0, 5.0));
    }));
    const Guid entity = world.GetEntityId(walker.Value());
    REQUIRE(fixture.Tick());

    REQUIRE(fixture.RequestRebase());
    REQUIRE(fixture.Tick());
    const ScriptSessionReload& result = fixture.session.LastReload();
    REQUIRE(result.error == ErrorCode::None);
    CHECK(result.report.regenerated == 1);
    // 실행 중 더한 root와 기본 root다.
    CHECK(result.report.regeneratedParts == 2);
    const ObjectHandle fresh = world.FindActorByEntityId(entity);
    REQUIRE(!fresh.IsNull());
    auto root =
        world.With<Actor>(fresh, [](Actor& actor) noexcept { return actor.RootComponent(); });
    REQUIRE(root && !root.Value().IsNull());
    CHECK(root.Value() != walkerScene);
    auto placed = world.With<SceneComponent>(root.Value(), [&](SceneComponent& scene) noexcept {
        return scene.Parent() == holderScene && scene.AttachSocketName() == StringView("Seat") &&
               scene.RelativeTransform().translation.Equals(Vec3d(0.0, 0.0, 5.0), 1.0e-9);
    });
    CHECK(placed && placed.Value());
    CHECK(!logs.Contains("was lost while it was regenerated"));
}

} // namespace script_world_regeneration_tests_file
