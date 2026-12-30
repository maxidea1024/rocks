#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/ModuleRegistration.h>
#include <Object/PropertyPath.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptRuntime/Tests/ScriptRuntimeTestSupport.h>
#include <ScriptWorld/ActorPhysicsEvents.h>
#include <ScriptWorld/ScriptSession.h>
#include <ScriptWorld/ScriptWorldModule.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <ScriptWorld/ScriptableComponent.generated.h>
#include <ScriptWorld/Tests/ScriptWorldTestSupport.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Physics/HitResult.generated.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/World.h>
#include <stdio.h>

// 물리 이벤트 batch 시험이다(Docs/Design/ScriptRuntime/15-EI3f.ko.md 19.9절 f3-D5 — f3c): World
// 외부 물리 통지(World::NotifyExternalPhysics — 발행 자리는 PhysicsEventField 시험)를 ScriptWorld가
// 쌓고 ScriptResume의 재개 앞에 자기 Actor의 Sparks instance(Actor 먼저, 그다음 컴포넌트)에 Trigger
// hook을 부른다. 인자(상대·trigger collider, 선언한 수만큼), 다음 프레임까지 미루기, Hit 무시, 꺼진
// instance와 파괴된 자기 Actor의 admission, 죽은 상대의 null을 본다. f3e(19.14절): 엔진 Actor 물리
// 이벤트(host 정의 이벤트)가 hook 다음에 다른 객체의 `on X.TriggerEntered` 등으로 간다.
using namespace rocks;
using namespace rocks::test::script_runtime;
using namespace rocks::test::script_world;
namespace script_world_physics_tests_file {

namespace {

constexpr double Frame = 1.0 / 60.0;
// 충돌 profile 표 없는 World의 상자 둘이 내는 경고 수다(CollisionProfileMissing — 그 밖의 경고는
// 없어야 한다).
constexpr uint32 BoxProfileWarnings = 2;

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true,
  "functions": [ { "name": "RequestDestroy", "id": @{Actor:RequestDestroy}, "deferred": true } ],
  "events": [
  { "name": "TriggerEntered", "id": #{TriggerEntered}, "parameters": [ { "name": "other", "type": "Actor" }, { "name": "trigger", "type": "PrimitiveComponent" } ] },
  { "name": "TriggerExited", "id": #{TriggerExited}, "parameters": [ { "name": "other", "type": "Actor" }, { "name": "trigger", "type": "PrimitiveComponent" } ] },
  { "name": "CollisionEntered", "id": #{CollisionEntered}, "parameters": [ { "name": "other", "type": "Actor" }, { "name": "hit", "type": "HitResult" } ] },
  { "name": "CollisionExited", "id": #{CollisionExited}, "parameters": [ { "name": "other", "type": "Actor" }, { "name": "hit", "type": "HitResult" } ] } ] },
{ "name": "Component", "id": @{Component}, "kind": "object" },
{ "name": "PrimitiveComponent", "id": @{PrimitiveComponent}, "kind": "object", "base": "Component" },
{ "name": "ScriptableComponent", "id": @{ScriptableComponent}, "kind": "object", "base": "Component", "scriptExtensible": true },
{ "name": "HitResult", "id": @{HitResult}, "kind": "struct", "constructible": false, "fields": [
  { "name": "Distance", "id": @{HitResult.distance}, "type": "float64", "access": "read" } ] }
] })";

// Recorder가 hook 순서(Gate 시작 1·끝 2, Sensor 시작 3·끝 4)와 인자 대조를 모은다.
constexpr StringView Program = R"(class Recorder : Actor {
    var Trace: int = 0;
    var Matched: int = 0;
    var Exits: int = 0;
    var Nulls: int = 0;
    var Expected: Actor?;
    var ExpectedTrigger: PrimitiveComponent?;

    fn Note(step: int) {
        Trace = Trace * 10 + step;
    }

    fn Exit() {
        Exits = Exits + 1;
    }

    fn SeeHit(other: Actor?, near: bool) {
        if (other == Expected) {
            Matched = Matched + 1;
        }
        if (near) {
            Matched = Matched + 100;
        }
    }

    fn See(other: Actor?, trigger: PrimitiveComponent?) {
        if (other == null) {
            Nulls = Nulls + 1;
        } else if (other == Expected) {
            Matched = Matched + 1;
        }
        if (trigger == ExpectedTrigger) {
            Matched = Matched + 10;
        }
    }
}

class Gate : Actor {
    var Board: Recorder?;

    on TriggerEnter(other: Actor, trigger: PrimitiveComponent) {
        if (let b = Board) {
            b.Note(1);
            b.See(other, trigger);
        }
    }

    on TriggerExit(other: Actor, trigger: PrimitiveComponent) {
        if (let b = Board) {
            b.Note(2);
            b.See(other, trigger);
        }
    }
}

class Crate : Actor {
    var Board: Recorder?;

    on CollisionEnter(other: Actor, hit: HitResult) {
        if (let b = Board) {
            b.Note(5);
            b.SeeHit(other, hit.Distance > 4.0 && hit.Distance < 6.0);
        }
    }

    on CollisionExit(other: Actor, hit: HitResult) {
        if (let b = Board) {
            b.Note(6);
            b.SeeHit(other, hit.Distance < 0.5);
        }
    }
}

// 다른 Actor의 물리 이벤트를 받는다(f3e): 겹침 시작 7·끝 8, 접촉 시작 9, 접촉 끝은 Exits.
class Watcher : Actor {
    var Board: Recorder?;
    var Watched: Actor?;
    var WatchedCrate: Actor?;

    on Watched.TriggerEntered(other: Actor, trigger: PrimitiveComponent) {
        if (let b = Board) {
            b.Note(7);
            b.See(other, trigger);
        }
    }

    on Watched.TriggerExited(_: Actor) {
        if (let b = Board) {
            b.Note(8);
        }
    }

    on WatchedCrate.CollisionEntered(other: Actor, hit: HitResult) {
        if (let b = Board) {
            b.Note(9);
            b.SeeHit(other, hit.Distance > 4.0 && hit.Distance < 6.0);
        }
    }

    on WatchedCrate.CollisionExited() {
        if (let b = Board) {
            b.Exit();
        }
    }
}

// 겹침 hook에서 자기 Actor 파괴를 요청한다(그 뒤 Actor 이벤트는 없다).
class Fuse : Actor {
    on TriggerEnter(_: Actor) {
        RequestDestroy();
    }
}

class Sensor : ScriptableComponent {
    var Board: Recorder?;

    on TriggerEnter(_: Actor) {
        if (let b = Board) {
            b.Note(3);
        }
    }

    on TriggerExit() {
        if (let b = Board) {
            b.Note(4);
        }
    }
}
)";

constexpr TypeId RecorderType{0, 0x901};
constexpr Guid TraceId{0, 0x911};
constexpr Guid MatchedId{0, 0x912};
constexpr Guid NullsId{0, 0x913};
constexpr Guid ExpectedId{0, 0x914};
constexpr Guid ExpectedTriggerId{0, 0x915};
constexpr Guid ExitsId{0, 0x916};
constexpr TypeId GateType{0, 0x902};
constexpr Guid GateBoardId{0, 0x921};
constexpr TypeId SensorType{0, 0x903};
constexpr TypeId CrateType{0, 0x904};
constexpr Guid CrateBoardId{0, 0x941};
// Collision 시험 hit의 거리(cm)다(Crate가 4–6 사이인지 본다).
constexpr double ContactDistance = 5.0;
constexpr Guid SensorBoardId{0, 0x931};
constexpr TypeId WatcherType{0, 0x905};
constexpr Guid WatcherBoardId{0, 0x951};
constexpr Guid WatchedId{0, 0x952};
constexpr Guid WatchedCrateId{0, 0x953};
constexpr TypeId FuseType{0, 0x906};

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Recorder", "id": "00000000000000000000000000000901", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Recorder.Trace", "id": "00000000000000000000000000000911", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Recorder.Matched", "id": "00000000000000000000000000000912", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Recorder.Nulls", "id": "00000000000000000000000000000913", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Recorder.Expected", "id": "00000000000000000000000000000914", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Recorder.ExpectedTrigger", "id": "00000000000000000000000000000915", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Gate", "id": "00000000000000000000000000000902", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Gate.Board", "id": "00000000000000000000000000000921", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Sensor", "id": "00000000000000000000000000000903", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Sensor.Board", "id": "00000000000000000000000000000931", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Crate", "id": "00000000000000000000000000000904", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Crate.Board", "id": "00000000000000000000000000000941", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Recorder.Exits", "id": "00000000000000000000000000000916", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Watcher", "id": "00000000000000000000000000000905", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Watcher.Board", "id": "00000000000000000000000000000951", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Watcher.Watched", "id": "00000000000000000000000000000952", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Watcher.WatchedCrate", "id": "00000000000000000000000000000953", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Fuse", "id": "00000000000000000000000000000906", "aliases": [], "retired": false }
] })json";

// schema 글자의 `#{Name}`을 엔진 Actor 물리 이벤트 ID로 바꾼다(host 정의 이벤트라 등록 ID 색인에
// 없다 — f3e-D5).
bool ExpandActorEvents(StringView text, StringBuilderBase& out) noexcept {
    struct Named {
        StringView name;
        Guid id;
    };
    const Named events[] = {{"TriggerEntered", actor_physics_events::TriggerEnteredId},
                            {"TriggerExited", actor_physics_events::TriggerExitedId},
                            {"CollisionEntered", actor_physics_events::CollisionEnteredId},
                            {"CollisionExited", actor_physics_events::CollisionExitedId}};
    usize at = 0;
    const usize size = text.ByteCount();
    const char* data = text.Data();
    while (at < size) {
        if (at + 1 < size && data[at] == '#' && data[at + 1] == '{') {
            usize end = at + 2;
            while (end < size && data[end] != '}') {
                ++end;
            }

            const StringView name(data + at + 2, end - at - 2);
            bool found = false;
            for (const Named& event : events) {
                if (event.name == name) {
                    AppendStableId(out, event.id);
                    found = true;
                }
            }

            if (!found || end == size) {
                return false;
            }

            at = end + 1;
            continue;
        }

        out.Append(StringView(data + at, 1));
        ++at;
    }

    return !out.HasFailed();
}

const WorldSubsystemType ScriptOnly[] = {ScriptWorldSubsystem::Type()};

// 타입·컴파일·session·World 한 벌이다: Recorder, Sensor를 단 Gate(trigger collider 상자 하나), 상대
// Actor(상자 하나). 소멸은 Shutdown → EndWorld → World 소멸 → 타입 순이다.
struct Fixture {
    Fixture() noexcept
        : types(allocator), modules(types, allocator), schema(allocator), compiled(allocator),
          session(allocator), reason(allocator) {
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

        CHECK(modules.Unregister().IsOk());
    }

    bool Prepare() noexcept {
        if (!RegisterWorldTypes(modules) || !RegisterScriptWorldTypes(modules)) {
            return FailWith("register", "types");
        }

        StringBuilder<4096> withEvents(allocator);
        if (!ExpandActorEvents(SchemaText, withEvents)) {
            return FailWith("schema", "actor events");
        }

        if (!ExpandSchema(types, Span<const NamedTypeId>(), withEvents.View(), schema)) {
            return FailWith("schema", schema.View());
        }

        module = compiled.Build(schema.View(), Program, "Main.spark", Manifest);
        if (module == nullptr) {
            return FailWith("compile", compiled.FirstDiagnostic());
        }

        if (!session.AddModule(*module, reason)) {
            return FailWith("module", reason.View());
        }

        WorldDesc desc;
        desc.name = "ScriptPhysics";
        desc.context = {0x53504859ull, 1};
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

        auto madeRecorder = world->SpawnActor(RecorderType);
        auto madeGate = world->SpawnActor(GateType);
        auto madeOther = world->SpawnActor<Actor>();
        auto madeCrate = world->SpawnActor(CrateType);
        auto madeFuse = world->SpawnActor(FuseType);
        if (!madeRecorder || !madeGate || !madeOther || !madeCrate || !madeFuse) {
            return FailWith("spawn", "actors");
        }

        fuse = madeFuse.Value();

        recorder = madeRecorder.Value();
        gate = madeGate.Value();
        other = madeOther.Value();
        crate = madeCrate.Value();
        auto madeSensor = world->AddComponent(gate, SensorType);
        auto madeBox = world->AddComponent<BoxComponent>(gate);
        auto madeOtherBox = world->AddComponent<BoxComponent>(other);
        if (!madeSensor || !madeBox || !madeOtherBox) {
            return FailWith("spawn", "components");
        }

        sensor = madeSensor.Value();
        box = madeBox.Value();
        otherBox = madeOtherBox.Value();
        return WriteRef(gate, GateBoardId, recorder) && WriteRef(sensor, SensorBoardId, recorder) &&
               WriteRef(crate, CrateBoardId, recorder) && WriteRef(recorder, ExpectedId, other) &&
               WriteRef(recorder, ExpectedTriggerId, box);
    }

    // watched·watchedCrate를 듣는 Watcher를 만든다(연결은 Enable 때 맺으므로 필드를 먼저 쓴다).
    ObjectHandle SpawnWatcher(ObjectHandle watched, ObjectHandle watchedCrate = {}) noexcept {
        auto made = world->SpawnActorDeferred(WatcherType);
        if (!made) {
            FailWith("spawn", "watcher");
            return {};
        }

        const ObjectHandle watcher = made.Value();
        if (!WriteRef(watcher, WatcherBoardId, recorder) ||
            !WriteRef(watcher, WatchedId, watched) ||
            (!watchedCrate.IsNull() && !WriteRef(watcher, WatchedCrateId, watchedCrate)) ||
            !world->FinishSpawning(watcher)) {
            FailWith("spawn", "watcher fields");
            return {};
        }

        return watcher;
    }

    bool WriteRef(ObjectHandle object, Guid id, ObjectHandle target) noexcept {
        FieldValue value(allocator);
        value.kind = ValueKind::WeakObjectReference;
        value.reference = target;
        const PathStep step{id};
        if (auto written = PathWrite(world->Objects(), world->Access(), object,
                                     PropertyPath{Span<const PathStep>(&step, 1)}, value);
            !written) {
            return FailWith("write", ErrorCodeName(written.Error()));
        }

        return true;
    }

    // gate 쪽 시점의 통지다(상대는 other·otherBox).
    void Notify(ExternalPhysicsNoticeKind kind, ObjectHandle self = {},
                ObjectHandle otherActor = {}, double distance = 0.0) noexcept {
        ExternalPhysicsNotice notice;
        notice.kind = kind;
        notice.hit.distance = distance;
        notice.actor = self.IsNull() ? gate : self;
        notice.myComponent = box;
        notice.otherActor = otherActor.IsNull() ? other : otherActor;
        notice.otherComponent = otherBox;
        world->NotifyExternalPhysics(notice);
    }

    bool Tick() noexcept {
        return world->Tick(Frame).IsOk();
    }

    bool IntIs(Guid id, int64 expected) noexcept {
        FieldValue value(allocator);
        const PathStep step{id};
        if (auto read = PathRead(world->Objects(), world->Access(), recorder,
                                 PropertyPath{Span<const PathStep>(&step, 1)}, value);
            !read) {
            return FailWith("read", ErrorCodeName(read.Error()));
        }

        if (value.signedInteger != expected) {
            char text[64];
            snprintf(text, sizeof(text), "%lld != %lld",
                     static_cast<long long>(value.signedInteger), static_cast<long long>(expected));
            return FailWith("value", StringView(text));
        }

        return true;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    StringBuilder<4096> schema;
    Compiled compiled;
    const sparks::BytecodeModule* module = nullptr;
    ScriptSession session;
    StringBuilder<512> reason;
    UniquePtr<World> world;
    ObjectHandle recorder;
    ObjectHandle gate;
    ObjectHandle sensor;
    ObjectHandle box;
    ObjectHandle other;
    ObjectHandle otherBox;
    ObjectHandle crate;
    ObjectHandle fuse;
    bool prepared = false;
};

} // namespace

// 통지는 쌓였다가 다음 ScriptResume에 Actor(1) → 컴포넌트(3) 순으로 전달되고, 끝도 같은 순(2 →
// 4)이다. 인자는 상대 Actor와 자기 collider이고(Gate가 대조 — 시작·끝 둘 다 11), 선언이 적은
// hook(Sensor)은 앞에서부터 받는다. Hit 통지는 Trigger hook이 아니다.
TEST(ScriptWorldPhysics_TriggerHooksReachActorThenComponents) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    fixture.Notify(ExternalPhysicsNoticeKind::OverlapBegin);
    CHECK(fixture.IntIs(TraceId, 0));
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(TraceId, 13));
    CHECK(fixture.IntIs(MatchedId, 11));
    fixture.Notify(ExternalPhysicsNoticeKind::Hit);
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(TraceId, 13));
    fixture.Notify(ExternalPhysicsNoticeKind::OverlapEnd);
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(TraceId, 1324));
    CHECK(fixture.IntIs(MatchedId, 22));
    CHECK(fixture.IntIs(NullsId, 0));
    CHECK(logs.Warnings() == BoxProfileWarnings);
    CHECK(logs.Contains("CollisionProfileMissing"));
}

// 같은 프레임의 통지 여럿은 쌓인 순서로 한 batch에 간다.
TEST(ScriptWorldPhysics_BatchKeepsNoticeOrder) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    fixture.Notify(ExternalPhysicsNoticeKind::OverlapBegin);
    fixture.Notify(ExternalPhysicsNoticeKind::OverlapEnd);
    fixture.Notify(ExternalPhysicsNoticeKind::OverlapBegin);
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(TraceId, 132413));
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(TraceId, 132413));
    CHECK(logs.Warnings() == BoxProfileWarnings);
    CHECK(logs.Contains("CollisionProfileMissing"));
}

// admission: 꺼진 Actor(그 컴포넌트도 꺼진다)는 받지 않고 다시 켜면 받는다. 죽은 상대는
// null이다. 파괴된 자기 Actor의 통지는 전달하지 않는다.
TEST(ScriptWorldPhysics_AdmissionSkipsDisabledAndDestroyed) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    World& world = *fixture.world;
    REQUIRE(world
                .With<Actor>(fixture.gate,
                             [](Actor& actor) noexcept { return actor.SetEnabled(false).IsOk(); })
                .Value());
    fixture.Notify(ExternalPhysicsNoticeKind::OverlapBegin);
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(TraceId, 0));
    REQUIRE(world
                .With<Actor>(fixture.gate,
                             [](Actor& actor) noexcept { return actor.SetEnabled(true).IsOk(); })
                .Value());
    fixture.Notify(ExternalPhysicsNoticeKind::OverlapBegin);
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(TraceId, 13));

    // 상대가 회수된 뒤의 통지(값 복사 뒤 상대가 사라진 경우)는 상대를 null로 넘긴다.
    const ObjectHandle gone = fixture.other;
    REQUIRE(world.DestroyActor(gone));
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.Tick());
    fixture.Notify(ExternalPhysicsNoticeKind::OverlapEnd, {}, gone);
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(TraceId, 1324));
    CHECK(fixture.IntIs(NullsId, 1));

    REQUIRE(world.DestroyActor(fixture.gate));
    fixture.Notify(ExternalPhysicsNoticeKind::OverlapBegin);
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(TraceId, 1324));
    CHECK(logs.Warnings() == BoxProfileWarnings);
    CHECK(logs.Contains("CollisionProfileMissing"));
}

// Collision(f3d): 접촉 쌍 시작·끝 통지가 CollisionEnter(상대, 통지의 hit 값)·CollisionExit(상대,
// 기본 hit)로 간다. hit 통지(접촉이 이어지는 동안 스텝마다)는 Collision hook이 아니다.
TEST(ScriptWorldPhysics_ContactNoticesReachCollisionHooks) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    fixture.Notify(ExternalPhysicsNoticeKind::ContactBegin, fixture.crate, {}, ContactDistance);
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(TraceId, 5));
    CHECK(fixture.IntIs(MatchedId, 101));
    fixture.Notify(ExternalPhysicsNoticeKind::Hit, fixture.crate, {}, ContactDistance);
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(TraceId, 5));
    fixture.Notify(ExternalPhysicsNoticeKind::ContactEnd, fixture.crate);
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(TraceId, 56));
    CHECK(fixture.IntIs(MatchedId, 202));
    // Trigger hook만 가진 Gate에는 접촉 통지가 아무것도 부르지 않는다.
    fixture.Notify(ExternalPhysicsNoticeKind::ContactBegin);
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(TraceId, 56));
    CHECK(logs.Warnings() == BoxProfileWarnings);
    CHECK(logs.Contains("CollisionProfileMissing"));
}

// f3e: 다른 Actor의 `on Gate.TriggerEntered`·`TriggerExited`, `on Crate.CollisionEntered`·
// `CollisionExited`가 그 Actor의 hook 다음(Actor → 컴포넌트 → 이벤트)에 받는다. 인자는 hook과 같고
// 인자를 적게 선언한 handler도 받는다. hit 통지는 이벤트도 아니다.
TEST(ScriptWorldPhysics_ActorEventsFollowHooks) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(!fixture.SpawnWatcher(fixture.gate, fixture.crate).IsNull());
    fixture.Notify(ExternalPhysicsNoticeKind::OverlapBegin);
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(TraceId, 137));
    CHECK(fixture.IntIs(MatchedId, 22));
    fixture.Notify(ExternalPhysicsNoticeKind::OverlapEnd);
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(TraceId, 137248));
    CHECK(fixture.IntIs(MatchedId, 33));
    fixture.Notify(ExternalPhysicsNoticeKind::ContactBegin, fixture.crate, {}, ContactDistance);
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(TraceId, 13724859));
    CHECK(fixture.IntIs(MatchedId, 235));
    fixture.Notify(ExternalPhysicsNoticeKind::Hit, fixture.crate, {}, ContactDistance);
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(TraceId, 13724859));
    fixture.Notify(ExternalPhysicsNoticeKind::ContactEnd, fixture.crate);
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(TraceId, 137248596));
    CHECK(fixture.IntIs(MatchedId, 336));
    CHECK(fixture.IntIs(ExitsId, 1));
    CHECK(fixture.IntIs(NullsId, 0));
    CHECK(logs.Warnings() == BoxProfileWarnings);
    CHECK(logs.Contains("CollisionProfileMissing"));
}

// f3e: 스크립트 없는 Actor도 발행자다. hook의 RequestDestroy는 단계 끝 적용이라 같은 batch의
// 이벤트는 가고, 다음 batch의 통지는 hook도 이벤트도 없다. 듣는 이 없는 발행자는 발행하지
// 않고(거짓), 인자 모양이 정의와 다르면 InvalidArgument다.
TEST(ScriptWorldPhysics_ActorEventsPublisherRules) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(!fixture.SpawnWatcher(fixture.other).IsNull());
    REQUIRE(!fixture.SpawnWatcher(fixture.fuse).IsNull());
    fixture.Notify(ExternalPhysicsNoticeKind::OverlapBegin, fixture.other, fixture.gate);
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(TraceId, 7));
    CHECK(fixture.IntIs(MatchedId, 10)); // 상대는 gate(Expected 아님), trigger는 box
    fixture.Notify(ExternalPhysicsNoticeKind::OverlapBegin, fixture.fuse);
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(TraceId, 77));
    CHECK(fixture.world->IsPendingDestroy(fixture.fuse) ||
          !fixture.world->GetActorState(fixture.fuse));
    fixture.Notify(ExternalPhysicsNoticeKind::OverlapBegin, fixture.fuse);
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(TraceId, 77));

    ScriptRuntime& runtime = *fixture.session.Runtime();
    const uint32 entered = fixture.session.ActorPhysicsEvent(ScriptPhysicsHook::TriggerEnter);
    const ObjectHandle pair[] = {fixture.gate, fixture.box};
    auto silent = runtime.EmitHostEvent(entered, fixture.crate, pair);
    REQUIRE(silent);
    CHECK(!silent.Value());
    auto heard = runtime.EmitHostEvent(entered, fixture.other, pair);
    REQUIRE(heard);
    CHECK(heard.Value());
    CHECK(fixture.IntIs(TraceId, 777));
    auto shortArguments =
        runtime.EmitHostEvent(entered, fixture.other, Span<const ObjectHandle>(pair, 1));
    CHECK(!shortArguments && shortArguments.Error() == ErrorCode::InvalidArgument);
    const HitResult hit;
    auto extraValue =
        runtime.EmitHostEvent(entered, fixture.other, pair, &hit, TypeIdOf<HitResult>());
    CHECK(!extraValue && extraValue.Error() == ErrorCode::InvalidArgument);
    const uint32 contact = fixture.session.ActorPhysicsEvent(ScriptPhysicsHook::CollisionEnter);
    auto noValue = runtime.EmitHostEvent(contact, fixture.other, Span<const ObjectHandle>(pair, 1));
    CHECK(!noValue && noValue.Error() == ErrorCode::InvalidArgument);
    auto outOfRange = runtime.EmitHostEvent(ScriptHost::MaxHostEvents, fixture.other, pair);
    CHECK(!outOfRange && outOfRange.Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Warnings() == BoxProfileWarnings);
}

// f3e-D1: 정의 거부(0 ID, 같은 ID, 배치 없는 struct, struct 둘, 인자 상한)와 정의와 다른 서술자의
// 링크 거부, 모듈을 더한 뒤의 정의(WrongContext)다.
TEST(ScriptWorldPhysics_HostEventDefinitionRules) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    const TypeId actor = ObjectTypeIdOf<Actor>();
    const ScriptHostEventParameter one[] = {{ScriptHostEventArgument::Object, actor}};
    const ScriptHostEventParameter notStruct[] = {{ScriptHostEventArgument::Struct, actor}};
    const ScriptHostEventParameter twoStructs[] = {
        {ScriptHostEventArgument::Struct, TypeIdOf<HitResult>()},
        {ScriptHostEventArgument::Struct, TypeIdOf<HitResult>()}};
    ScriptHostEventParameter many[ScriptHost::MaxHostEventParameters + 1];
    for (ScriptHostEventParameter& parameter : many) {
        parameter = {ScriptHostEventArgument::Object, actor};
    }

    constexpr Guid OtherEventId{0, 0x9e1};
    uint32 rejected = 0;
    {
        ScriptRuntime runtime(fixture.allocator, fixture.world->Objects(), fixture.world->Access());
        auto zero = runtime.DefineHostEvent({actor, Guid{}, "Zero", one});
        CHECK(!zero && zero.Error() == ErrorCode::InvalidArgument);
        // TriggerEntered를 인자 하나로 정의하면 모듈의 두 인자 참조가 링크에서 거부된다.
        auto narrow = runtime.DefineHostEvent(
            {actor, actor_physics_events::TriggerEnteredId, "TriggerEntered", one});
        REQUIRE(narrow);
        CHECK(narrow.Value() == 0);
        auto twice = runtime.DefineHostEvent(
            {actor, actor_physics_events::TriggerEnteredId, "TriggerEntered", one});
        CHECK(!twice && twice.Error() == ErrorCode::InvalidArgument);
        auto badStruct = runtime.DefineHostEvent({actor, OtherEventId, "Other", notStruct});
        CHECK(!badStruct && badStruct.Error() == ErrorCode::InvalidArgument);
        auto doubled = runtime.DefineHostEvent({actor, OtherEventId, "Other", twoStructs});
        CHECK(!doubled && doubled.Error() == ErrorCode::InvalidArgument);
        auto wide = runtime.DefineHostEvent({actor, OtherEventId, "Other", many});
        CHECK(!wide && wide.Error() == ErrorCode::InvalidArgument);
        rejected = 5;
        StringBuilder<512> why(fixture.allocator);
        auto linked = runtime.AddModule(*fixture.module, why);
        CHECK(!linked);
        CHECK(why.View().Contains("differs from the host event"));
    }

    auto late = fixture.session.Runtime()->DefineHostEvent({actor, OtherEventId, "Other", one});
    CHECK(!late && late.Error() == ErrorCode::WrongContext);
    CHECK(logs.Contains("was not defined"));
    CHECK(logs.Contains("must be defined before any module is added"));
    CHECK(logs.Warnings() >= BoxProfileWarnings + rejected + 1);
}

} // namespace script_world_physics_tests_file
