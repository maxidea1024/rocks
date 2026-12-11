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
#include <ScriptWorld/ScriptableComponent.generated.h>
#include <ScriptWorld/Tests/ScriptWorldTestSupport.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/World.h>
#include <stdio.h>

// 물리 이벤트 batch 시험이다(Docs/Design/ScriptRuntime/15-EI3f.ko.md 19.9절 f3-D5 — f3c): World
// 외부 물리 통지(World::NotifyExternalPhysics — 발행 자리는 PhysicsEventField 시험)를 ScriptWorld가
// 쌓고 ScriptResume의 재개 앞에 자기 Actor의 Sparks instance(Actor 먼저, 그다음 컴포넌트)에 Trigger
// hook을 부른다. 인자(상대·trigger collider, 선언한 수만큼), 다음 프레임까지 미루기, Hit 무시, 꺼진
// instance와 파괴된 자기 Actor의 admission, 죽은 상대의 null을 본다.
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
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true },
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
    var Nulls: int = 0;
    var Expected: Actor?;
    var ExpectedTrigger: PrimitiveComponent?;

    fn Note(step: int) {
        Trace = Trace * 10 + step;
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
constexpr TypeId GateType{0, 0x902};
constexpr Guid GateBoardId{0, 0x921};
constexpr TypeId SensorType{0, 0x903};
constexpr TypeId CrateType{0, 0x904};
constexpr Guid CrateBoardId{0, 0x941};
// Collision 시험 hit의 거리(cm)다(Crate가 4–6 사이인지 본다).
constexpr double ContactDistance = 5.0;
constexpr Guid SensorBoardId{0, 0x931};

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
{ "kind": "field", "name": "Game/Main.Crate.Board", "id": "00000000000000000000000000000941", "aliases": [], "retired": false }
] })json";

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

        if (!ExpandSchema(types, Span<const NamedTypeId>(), SchemaText, schema)) {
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
        if (!madeRecorder || !madeGate || !madeOther || !madeCrate) {
            return FailWith("spawn", "actors");
        }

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

} // namespace script_world_physics_tests_file
