#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/ModuleRegistration.h>
#include <Object/PropertyPath.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptRuntime/Tests/ScriptRuntimeTestSupport.h>
#include <ScriptWorld/ScriptSession.h>
#include <ScriptWorld/ScriptWorldModule.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <ScriptWorld/Tests/ScriptWorldTestSupport.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/World.h>

// R3 재생성(Docs/Design/ScriptRuntime/28-EI6-Plan.ko.md 32.42절 EI6c4b)의 끝까지 시험이다: World
// 프레임 끝에 적용한 기반 변경 reload가 그 클래스(와 파생)의 Actor를 같은 Entity의 새 Actor로
// 바꾸고 쓴 필드·owner를 옮기며 다른 스크립트 참조를 새 Actor로 돌린다. Start는 새 생명이라 다시
// 돈다. 종료 hook이 바뀐 클래스 객체를 만들면 거부하고 옛 revision으로 다시 만든다.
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
{ "name": "World", "id": @{ScriptWorldContext}, "kind": "object", "functions": [
  { "name": "SpawnActor", "id": "00000000535753410000005350415701", "parameters": [ { "name": "type", "type": "Class<Actor>" }, { "name": "at", "type": "Transform" } ], "returns": "Result<Actor>", "effects": [ "spawn" ] } ] }
] })";

// 첫 revision: Walker(와 파생 Runner)는 Actor에서 바로 나온다. Disable에서 Spawn 클래스가 있으면
// 그 Actor를 만든다(되살리기 시험 — Steps가 3이 되면 그만둔다, World 종료가 만들지 않게).
constexpr StringView ProgramV1 = R"(open class Walker : Actor {
    var Steps: int = 0;
    var Starts: int = 0;
    var Buddy: Actor?;
    var Spawn: Class<Actor>? = null;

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
    var Steps: int = 0;
    var Starts: int = 0;
    var Buddy: Actor?;
    var Spawn: Class<Actor>? = null;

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
        WorldDesc desc;
        desc.name = "Regeneration";
        desc.context = {0x5245474eull, 1};
        desc.timeStep = {Frame, 0.25, 8};
        desc.subsystems = ScriptOnly;
        desc.outerSubsystems = {&FindSession, &session};
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!created) {
            return FailWith("world", "create");
        }

        world = Move(created.Value());
        return (world->Initialize() && world->BeginPlay()) || FailWith("world", "start");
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

// 종료 hook이 바뀐 클래스 객체를 새로 만들면 reload는 거부되고(Busy — 원인) 끝낸 Actor는 옛
// revision으로 같은 Entity에 다시 만들어진다(쓴 값 유지, Start 다시, Warning 로그).
TEST(ScriptWorld_RegenerationRollsBackWhenEndSpawns) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Open());
    World& world = *fixture.world;
    auto walker = world.SpawnActor(WalkerType);
    REQUIRE(walker);
    REQUIRE(fixture.WriteClass(walker.Value(), SpawnId, WalkerType));
    const Guid entity = world.GetEntityId(walker.Value());
    REQUIRE(fixture.Tick());

    REQUIRE(fixture.RequestRebase());
    REQUIRE(fixture.Tick());
    const ScriptSessionReload& result = fixture.session.LastReload();
    CHECK(result.error == ErrorCode::Busy);
    CHECK(result.reason.Find("made an object of a changed Sparks class",
                             StringComparison::CaseSensitive) != StringView::NotFound);
    const ObjectHandle again = world.FindActorByEntityId(entity);
    REQUIRE(!again.IsNull());
    CHECK(again != walker.Value());
    CHECK(fixture.Int(again, StepsId) == 2);
    CHECK(fixture.Int(again, LevelId) == -1); // 옛 revision — Base 필드가 없다
    CHECK(logs.Contains("1 were made again with the previous revision and 0 were lost"));

    // 다시 만든 Actor는 옛 revision으로 계속 돈다(Start 다시).
    REQUIRE(fixture.Tick());
    CHECK(fixture.Int(again, StepsId) == 3);
    CHECK(fixture.Int(again, StartsId) == 2);
}

} // namespace script_world_regeneration_tests_file
