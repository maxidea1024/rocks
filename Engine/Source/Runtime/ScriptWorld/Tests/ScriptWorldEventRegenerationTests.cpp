#include <ReflectionTestFixtures/ScriptEventFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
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

// R3 재생성의 종료 hook이 엔진 Event 연결을 바꾸는 경우의 시험이다(Docs/Design/ScriptRuntime/
// 28-EI6-Plan.ko.md 32.72절 EI6c5e5): 옛 Listener의 Disable이 원천 필드를 다른 발행자로 바꿔도
// 끝난 instance의 연결은 남지 않고, 새 Listener는 종료 앞에 보관한 원천에 다시 연결한다.
using namespace rocks;
using namespace rocks::test::script_runtime;
using namespace rocks::test::script_world;
using reflection_fixture::EventBeacon;
namespace script_world_event_regeneration_tests_file {

namespace {

constexpr double Frame = 1.0 / 60.0;

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true },
{ "name": "EventBeacon", "id": @{EventBeacon}, "kind": "object", "events": [
  { "name": "Scored", "id": @{EventBeacon.scored}, "parameters": [ { "name": "amount", "type": "int32" } ] } ] }
] })";

// 첫 revision: Listener는 Source의 Scored를 받고, 종료 hook(Disable)은 Source를 Other로 바꾸고
// Counter(두 revision에서 같은 Tally — 재생성하지 않는다)의 Count를 올린다(hook이 돌았다는 표지).
constexpr StringView ProgramV1 = R"(class Tally : Actor {
    var Count: int32 = 0;

    fn Bump() {
        Count = Count + 1;
    }
}

class Listener : Actor {
    var Source: EventBeacon?;
    var Other: EventBeacon?;
    var Counter: Tally?;
    var Total: int32 = 0;

    on Source.Scored(amount: int32) { Total = Total + amount; }

    on Disable() {
        Source = Other;
        if (let tally = Counter) {
            tally.Bump();
        }
    }
}
)";

// Listener의 기반을 새 Sparks 클래스 Base로 바꾼 revision이다(R3 — 재생성).
constexpr StringView ProgramRebase = R"(open class Base : Actor {
    var Level: int32 = 7;
}

class Tally : Actor {
    var Count: int32 = 0;

    fn Bump() {
        Count = Count + 1;
    }
}

class Listener : Base {
    var Source: EventBeacon?;
    var Other: EventBeacon?;
    var Counter: Tally?;
    var Total: int32 = 0;

    on Source.Scored(amount: int32) { Total = Total + amount; }

    on Disable() {
        Source = Other;
        if (let tally = Counter) {
            tally.Bump();
        }
    }
}
)";

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Listener", "id": "00000000000000000000000000000901", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Listener.Source", "id": "00000000000000000000000000000911", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Listener.Other", "id": "00000000000000000000000000000912", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Listener.Total", "id": "00000000000000000000000000000913", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Listener.Counter", "id": "00000000000000000000000000000916", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Tally", "id": "00000000000000000000000000000903", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Tally.Count", "id": "00000000000000000000000000000915", "aliases": [], "retired": false }
] })json";

constexpr StringView RebaseManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Listener", "id": "00000000000000000000000000000901", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Listener.Source", "id": "00000000000000000000000000000911", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Listener.Other", "id": "00000000000000000000000000000912", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Listener.Total", "id": "00000000000000000000000000000913", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Listener.Counter", "id": "00000000000000000000000000000916", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Tally", "id": "00000000000000000000000000000903", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Tally.Count", "id": "00000000000000000000000000000915", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Base", "id": "00000000000000000000000000000902", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Base.Level", "id": "00000000000000000000000000000914", "aliases": [], "retired": false }
] })json";

constexpr TypeId ListenerType{0, 0x901};
constexpr Guid SourceId{0, 0x911};
constexpr Guid OtherId{0, 0x912};
constexpr Guid TotalId{0, 0x913};
constexpr TypeId TallyType{0, 0x903};
constexpr Guid CountId{0, 0x915};
constexpr Guid CounterId{0, 0x916};

const WorldSubsystemType ScriptOnly[] = {ScriptWorldSubsystem::Type()};

// 타입·컴파일(두 revision)·session·World와 발행자 둘이다. 소멸은 발행자 → Shutdown → EndWorld →
// World 소멸 → session → 타입 순이다.
struct Fixture {
    Fixture() noexcept
        : types(allocator), modules(types, allocator), schema(allocator), first(allocator),
          rebase(allocator), session(allocator), reason(allocator) {
        prepared = Prepare();
    }

    ~Fixture() {
        near = RootRef<EventBeacon>();
        far = RootRef<EventBeacon>();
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
        if (!RegisterWorldTypes(modules) || !RegisterScriptWorldTypes(modules) ||
            !generated::ReflectionTestFixtures::RegisterModuleTypes(modules)) {
            return FailWith("register", "types");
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

        if (!session.AddModule(*v1, reason)) {
            return FailWith("module", reason.View());
        }

        WorldDesc desc;
        desc.name = "EventRegeneration";
        desc.context = {0x45564752ull, 1};
        desc.timeStep = {Frame, 0.25, 8};
        desc.subsystems = ScriptOnly;
        desc.outerSubsystems = {&FindSession, &session};
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!created) {
            return FailWith("world", ErrorCodeName(created.Error()));
        }

        world = Move(created.Value());
        if (!world->Initialize() || !world->BeginPlay()) {
            return FailWith("world", "start");
        }

        auto madeNear =
            world->Objects().NewObject<EventBeacon>(world->Access(), TypeIdOf<EventBeacon>());
        auto madeFar =
            world->Objects().NewObject<EventBeacon>(world->Access(), TypeIdOf<EventBeacon>());
        if (!madeNear || !madeFar) {
            return FailWith("beacon", "create");
        }

        near = Move(madeNear.Value());
        far = Move(madeFar.Value());
        return true;
    }

    EventBeacon* Raw(ObjectHandle beacon) noexcept {
        auto borrow = world->Objects().ResolveForWrite<EventBeacon>(world->Access(), beacon);
        if (!borrow) {
            return nullptr;
        }

        auto object = borrow.Value().Get();
        return object ? object.Value() : nullptr;
    }

    // beacon이 Scored를 amount로 발행한다(스크립트 단계 밖 — 다음 단계에 전달).
    bool Score(ObjectHandle beacon, int32 amount) noexcept {
        EventBeacon* raw = Raw(beacon);
        if (raw == nullptr) {
            return FailWith("beacon", "resolve");
        }

        access = world->Access(); // EventContext는 참조를 쥔다(World::Access는 값이다)
        raw->scored.Broadcast(EventContext{world->Objects(), access, beacon}, amount);
        return true;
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

    bool WriteRef(ObjectHandle object, Guid id, ObjectHandle target) noexcept {
        FieldValue value(allocator);
        value.kind = ValueKind::WeakObjectReference;
        value.reference = target;
        const PathStep step{id};
        return static_cast<bool>(PathWrite(world->Objects(), world->Access(), object,
                                           PropertyPath{Span<const PathStep>(&step, 1)}, value)) ||
               FailWith("write", "reference");
    }

    ObjectHandle Ref(ObjectHandle object, Guid id) noexcept {
        FieldValue value(allocator);
        const PathStep step{id};
        auto read = PathRead(world->Objects(), world->Access(), object,
                             PropertyPath{Span<const PathStep>(&step, 1)}, value);
        return read ? value.reference : ObjectHandle{};
    }

    int64 Int(ObjectHandle object, Guid id) noexcept {
        FieldValue value(allocator);
        const PathStep step{id};
        auto read = PathRead(world->Objects(), world->Access(), object,
                             PropertyPath{Span<const PathStep>(&step, 1)}, value);
        return read ? value.signedInteger : -1;
    }

    ScriptRuntime& Runtime() noexcept {
        return *session.Runtime();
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
    StringBuilder<256> reason;
    UniquePtr<World> world;
    RootRef<EventBeacon> near;
    RootRef<EventBeacon> far;
    ObjectAccessContext access{};
    bool prepared = false;
};

} // namespace

// 옛 Listener의 Disable이 Source를 far로 바꿔도(종료 hook — 값 보관 뒤, Tally Count가 hook이
// 한 번 돌았음을 보인다) 끝난 instance의 연결은 남지 않는다: 새 Listener의 Source는 보관한 near이고
// 구독은 reload 직후부터 near 하나다. far 발행은 아무도 받지 않고 near 발행은 새 Listener가 받는다
// (쓴 Total도 이어진다).
TEST(ScriptWorld_RegenerationEndingHookRewiresNoStaleEvent) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    World& world = *fixture.world;
    auto tally = world.SpawnActor(TallyType);
    REQUIRE(tally);
    auto listener = world.SpawnActorDeferred(ListenerType);
    REQUIRE(listener);
    const ObjectHandle nearBeacon = fixture.near.Handle();
    const ObjectHandle farBeacon = fixture.far.Handle();
    REQUIRE(fixture.WriteRef(listener.Value(), SourceId, nearBeacon));
    REQUIRE(fixture.WriteRef(listener.Value(), OtherId, farBeacon));
    REQUIRE(fixture.WriteRef(listener.Value(), CounterId, tally.Value()));
    REQUIRE(world.FinishSpawning(listener.Value()));
    const Guid entity = world.GetEntityId(listener.Value());
    CHECK(fixture.Runtime().EngineEventSubscriptions() == 1);
    REQUIRE(fixture.Score(nearBeacon, 3));
    REQUIRE(fixture.Tick());
    CHECK(fixture.Int(listener.Value(), TotalId) == 3);

    REQUIRE(fixture.RequestRebase());
    REQUIRE(fixture.Tick());
    const ScriptSessionReload& result = fixture.session.LastReload();
    REQUIRE(result.error == ErrorCode::None || FailWith("reload", result.reason));
    CHECK(result.report.regenerated == 1);
    const ObjectHandle fresh = world.FindActorByEntityId(entity);
    REQUIRE(!fresh.IsNull());
    CHECK(fresh != listener.Value());
    CHECK(fixture.Ref(fresh, SourceId) == nearBeacon);
    CHECK(fixture.Int(fresh, TotalId) == 3);
    CHECK(fixture.Ref(fresh, CounterId) == tally.Value());
    CHECK(fixture.Int(tally.Value(), CountId) == 1);
    CHECK(fixture.Runtime().EngineEventSubscriptions() == 1);

    REQUIRE(fixture.Tick());
    CHECK(fixture.Runtime().EngineEventSubscriptions() == 1);
    CHECK(fixture.Int(tally.Value(), CountId) == 1);
    REQUIRE(fixture.Score(farBeacon, 100));
    REQUIRE(fixture.Score(nearBeacon, 4));
    REQUIRE(fixture.Tick());
    CHECK(fixture.Int(fresh, TotalId) == 7);
    CHECK(fixture.Runtime().DroppedEngineEvents() == 0);
    CHECK(!logs.Contains("was lost while it was regenerated"));
}

} // namespace script_world_event_regeneration_tests_file
