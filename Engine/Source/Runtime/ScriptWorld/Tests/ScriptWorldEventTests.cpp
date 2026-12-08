#include <ReflectionTestFixtures/ScriptEventFixture.generated.h>
#include <ReflectionTestFixtures/ScriptExposureFixture.generated.h>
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
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/World.h>
#include <stdio.h>

// 엔진 Event → Sparks handler 통합 시험이다(Docs/Design/ScriptRuntime/13-EI3c-EI3d.ko.md
// d1-D4·D5·D6 — EI3d1a): EventBeacon(ReflectionTestFixtures의 ScriptAssignable 이벤트)을 원천
// 필드로 가진 Sparks Actor가 `on Source.X`로 받는다. 스크립트 단계 밖 발행은 다음 단계에 한 번
// 전달되고(C++ 구독자는 발행 때 먼저 불린다), 인자(정수·문자열 + enum·인자 없음·약한 참조)가 VM
// 값으로 온다. 같은 발행자의 구독자 둘은 엔진 구독을 이벤트마다 하나만 쓰고, 마지막 구독자가
// 사라지면 구독이 0이다. 살아 있는 발행자의 Clear는 다음 경계에 다시 구독하고, 발행자 파괴는 이월
// 항목을 먼저 전달한 뒤 연결을 지운다. 발행자가 Busy인 동안 생긴 연결은 수리 대기였다가 다음 경계에
// 구독한다. 엔진 Event 대기(`await Source.Pinged` — d1b1)는 연결과 같은 엔진 구독을 쓰고, C++
// 발행이 다음 단계에 대기를 깨우며, 발행자 정리·파괴는 기다리는 실행을 취소한다.
using namespace rocks;
using namespace rocks::test::script_runtime;
using reflection_fixture::BeaconMood;
using reflection_fixture::EventBeacon;
using reflection_fixture::ScriptExposurePair;
namespace script_world_event_tests_file {

namespace {

constexpr usize SchemaBytes = 4096;
constexpr double Frame = 1.0 / 60.0;
constexpr usize ListenerEvents = 8;

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true },
{ "name": "BeaconMood", "id": @{BeaconMood}, "kind": "enum", "cases": ["Calm", "Alert"] },
{ "name": "Pair", "id": @{ScriptExposurePair}, "kind": "struct", "fields": [
  { "name": "Fixed", "id": @{ScriptExposurePair.fixed}, "type": "int32", "access": "read" },
  { "name": "Open", "id": @{ScriptExposurePair.open}, "type": "int32", "access": "readWrite" } ] },
{ "name": "EventBeacon", "id": @{EventBeacon}, "kind": "object", "events": [
  { "name": "Scored", "id": @{EventBeacon.scored}, "parameters": [ { "name": "amount", "type": "int32" } ] },
  { "name": "Tagged", "id": @{EventBeacon.tagged}, "parameters": [ { "name": "label", "type": "string" }, { "name": "mood", "type": "BeaconMood" } ] },
  { "name": "Pinged", "id": @{EventBeacon.pinged} },
  { "name": "Linked", "id": @{EventBeacon.linked}, "parameters": [ { "name": "other", "type": "EventBeacon?" } ] },
  { "name": "Paired", "id": @{EventBeacon.paired}, "parameters": [ { "name": "pair", "type": "Pair" } ] },
  { "name": "Moved", "id": @{EventBeacon.moved}, "parameters": [ { "name": "where", "type": "vec3" } ] },
  { "name": "Limited", "id": @{EventBeacon.limited}, "parameters": [ { "name": "limit", "type": "int32?" } ] },
  { "name": "Noted", "id": @{EventBeacon.noted}, "parameters": [ { "name": "note", "type": "string?" } ] } ] }
] })";

constexpr StringView Program = R"(class Listener : Actor {
    var Source: EventBeacon?;
    var Total: int32 = 0;
    var Feeling: int32 = 0;
    var Labeled: int32 = 0;
    var Pings: int32 = 0;
    var LinkedNull: int32 = 0;
    var LinkedSeen: int32 = 0;
    var PairSum: int32 = 0;
    var Moves: int32 = 0;
    var Limits: int32 = 0;
    var Notes: int32 = 0;

    on Source.Scored(amount: int32) { Total = Total + amount; }
    on Source.Tagged(label: string, mood: BeaconMood) {
        if (label == "hi") { Labeled = Labeled + 1; }
        if (mood == BeaconMood.Alert) { Feeling = 2; } else { Feeling = 1; }
    }
    on Source.Pinged() { Pings = Pings + 1; }
    on Source.Linked(other: EventBeacon?) {
        if (other == null) { LinkedNull = LinkedNull + 1; } else { LinkedSeen = LinkedSeen + 1; }
    }
    on Source.Paired(pair: Pair) { PairSum = PairSum + pair.Fixed * 100 + pair.Open; }
    on Source.Moved(where: vec3) {
        if (where.X > 1.4 && where.X < 1.6 && where.Y > 0.2 && where.Y < 0.3 && where.Z < -1.9 &&
            where.Z > -2.1) {
            Moves = Moves + 1;
        }
    }
    on Source.Limited(limit: int32?) {
        if (let value = limit) { Limits = Limits + value; } else { Limits = Limits + 1000; }
    }
    on Source.Noted(note: string?) {
        if (let text = note) {
            if (text == "memo") { Notes = Notes + 1; }
        } else {
            Notes = Notes + 10;
        }
    }
}

class Waiter : Actor {
    var Source: EventBeacon?;
    var Woke: int32 = 0;
    var Pings: int32 = 0;

    on Source.Pinged() { Pings = Pings + 1; }

    on Start() {
    }

    async fn Listen() {
        while (Woke < 100) {
            if (let s = Source) {
                await s.Pinged;
                Woke = Woke + 1;
            } else {
                return;
            }
        }
    }
}
)";

constexpr TypeId ListenerType{0, 0x801};
constexpr Guid SourceId{0, 0x811};
constexpr Guid TotalId{0, 0x812};
constexpr Guid FeelingId{0, 0x813};
constexpr Guid LabeledId{0, 0x814};
constexpr Guid PingsId{0, 0x815};
constexpr Guid LinkedNullId{0, 0x816};
constexpr Guid LinkedSeenId{0, 0x817};
constexpr Guid PairSumId{0, 0x818};
constexpr Guid MovesId{0, 0x819};
constexpr Guid LimitId{0, 0x81c};
constexpr Guid NotesId{0, 0x81d};
constexpr TypeId WaiterType{0, 0x802};
constexpr Guid WaiterSourceId{0, 0x821};
constexpr Guid WokeId{0, 0x822};
constexpr Guid WaiterPingsId{0, 0x823};

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Listener", "id": "00000000000000000000000000000801", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Listener.Source", "id": "00000000000000000000000000000811", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Listener.Total", "id": "00000000000000000000000000000812", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Listener.Feeling", "id": "00000000000000000000000000000813", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Listener.Labeled", "id": "00000000000000000000000000000814", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Listener.Pings", "id": "00000000000000000000000000000815", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Listener.LinkedNull", "id": "00000000000000000000000000000816", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Listener.LinkedSeen", "id": "00000000000000000000000000000817", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Listener.PairSum", "id": "00000000000000000000000000000818", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Listener.Moves", "id": "00000000000000000000000000000819", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Listener.Limits", "id": "0000000000000000000000000000081c", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Listener.Notes", "id": "0000000000000000000000000000081d", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Waiter", "id": "00000000000000000000000000000802", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Waiter.Source", "id": "00000000000000000000000000000821", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Waiter.Woke", "id": "00000000000000000000000000000822", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Waiter.Pings", "id": "00000000000000000000000000000823", "aliases": [], "retired": false }
] })json";

void* FindSession(const void* context, SubsystemKey key) noexcept {
    return key == SubsystemKeyOf<ScriptSession>() ? const_cast<void*>(context) : nullptr;
}

const WorldSubsystemType ScriptOnly[] = {ScriptWorldSubsystem::Type()};

// 타입·컴파일·session·World 한 벌과 EventBeacon 하나다. 소멸은 Shutdown → EndWorld → World 소멸 →
// session → 타입 순이다.
struct Fixture {
    Fixture() noexcept
        : types(allocator), modules(types, allocator), schema(allocator), compiled(allocator),
          session(allocator), reason(allocator) {
        prepared = Prepare();
    }

    ~Fixture() {
        beacon = RootRef<EventBeacon>();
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
        if (!RegisterWorldTypes(modules) || !RegisterScriptWorldTypes(modules) ||
            !generated::ReflectionTestFixtures::RegisterModuleTypes(modules)) {
            return FailWith("register", "types");
        }

        const NamedTypeId named[] = {{"BeaconMood", GeneratedType<BeaconMood>::Id()}};
        if (!ExpandSchema(types, Span<const NamedTypeId>(named, 1), SchemaText, schema)) {
            return FailWith("schema", schema.View());
        }

        module = compiled.Build(schema.View(), Program, "Main.spark", Manifest);
        if (module == nullptr) {
            return FailWith("compile", compiled.FirstDiagnostic());
        }

        // Waiter의 Start hook 자리는 정지할 수 있는 Listen으로 바꾼다(엔진 Event 대기 — 모사).
        auto& hooks = const_cast<sparks::BytecodeModule*>(module)->hooks;
        const sparks::BytecodeClass& waiter = module->classes[ClassNamed(*module, "Waiter")];
        bool replaced = false;
        for (uint32 hook = waiter.firstHook; hook < waiter.firstHook + waiter.hookCount; ++hook) {
            if (hooks[hook].kind == sparks::BytecodeHookKind::Start) {
                hooks[hook].function = FunctionNamed(*module, "Waiter.Listen");
                replaced = true;
            }
        }

        if (!replaced) {
            return FailWith("hook", "Waiter.Start");
        }

        if (!session.AddModule(*module, reason)) {
            return FailWith("module", reason.View());
        }

        WorldDesc desc;
        desc.name = "ScriptEvents";
        desc.context = {0x53455654ull, 1};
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

        auto made =
            world->Objects().NewObject<EventBeacon>(world->Access(), TypeIdOf<EventBeacon>());
        if (!made) {
            return FailWith("beacon", ErrorCodeName(made.Error()));
        }

        beacon = Move(made.Value());
        return Raw() != nullptr;
    }

    EventBeacon* Raw() noexcept {
        auto borrow = world->Objects().ResolveForWrite<EventBeacon>(world->Access(), Beacon());
        if (!borrow) {
            return nullptr;
        }

        auto object = borrow.Value().Get();
        return object ? object.Value() : nullptr;
    }

    ObjectHandle Beacon() const noexcept {
        return beacon.Handle();
    }

    EventContext Context() noexcept {
        access = world->Access(); // EventContext는 참조를 쥔다(World::Access는 값이다)
        return EventContext{world->Objects(), access, Beacon()};
    }

    ScriptRuntime& Runtime() noexcept {
        return *session.Runtime();
    }

    // 논리 파괴 정리처럼 beacon의 노출 이벤트를 모두 비운다(EventReflection ED8).
    void ClearBeacon(EventBeacon& target) noexcept {
        target.scored.Clear();
        target.tagged.Clear();
        target.pinged.Clear();
        target.linked.Clear();
        target.paired.Clear();
        target.moved.Clear();
        target.limited.Clear();
        target.noted.Clear();
    }

    // Source를 beacon으로 둔 Listener를 Spawn한다(Enable이 연결한다).
    // linkBeacon이면 Source를 Beacon으로 두고 만든다(거짓이면 연결 없는 listener — 수명 진입만).
    Result<ObjectHandle> SpawnListener(bool linkBeacon = true,
                                       TypeId type = ListenerType) noexcept {
        auto actor = world->SpawnActorDeferred(type);
        if (!actor) {
            return actor;
        }

        if (!linkBeacon) {
            if (auto finished = world->FinishSpawning(actor.Value()); !finished) {
                return Result<ObjectHandle>::Failure(finished.Error());
            }

            return actor;
        }

        FieldValue value(allocator);
        value.kind = ValueKind::WeakObjectReference;
        value.reference = Beacon();
        const PathStep step{type == WaiterType ? WaiterSourceId : SourceId};
        if (auto written = PathWrite(world->Objects(), world->Access(), actor.Value(),
                                     PropertyPath{Span<const PathStep>(&step, 1)}, value);
            !written) {
            return Result<ObjectHandle>::Failure(written.Error());
        }

        if (auto finished = world->FinishSpawning(actor.Value()); !finished) {
            return Result<ObjectHandle>::Failure(finished.Error());
        }

        return actor;
    }

    bool Tick() noexcept {
        return world->Tick(Frame).IsOk();
    }

    bool IntIs(ObjectHandle object, Guid id, int64 expected) noexcept {
        FieldValue value(allocator);
        const PathStep step{id};
        if (auto read = PathRead(world->Objects(), world->Access(), object,
                                 PropertyPath{Span<const PathStep>(&step, 1)}, value);
            !read) {
            return FailWith("read", ErrorCodeName(read.Error()));
        }

        if (value.signedInteger != expected) {
            char text[64];
            snprintf(text, sizeof(text), "actual %lld",
                     static_cast<long long>(value.signedInteger));
            return FailWith("value", StringView(text));
        }

        return true;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    StringBuilder<SchemaBytes> schema;
    Compiled compiled;
    const sparks::BytecodeModule* module = nullptr;
    ScriptSession session;
    StringBuilder<256> reason;
    UniquePtr<World> world;
    RootRef<EventBeacon> beacon;
    ObjectAccessContext access{};
    bool prepared = false;
};

} // namespace

// 스크립트 단계 밖 발행은 다음 단계에 한 번(C++ 구독자는 발행 때), 인자 넷 형식, 구독자 둘이 같은
// 엔진 구독을 쓰고 마지막 구독자가 사라지면 구독이 0이다.
TEST(ScriptWorldEvents_DeliverNextStage) {
    Fixture fixture;
    REQUIRE(fixture.prepared);
    auto first = fixture.SpawnListener();
    REQUIRE(first);
    CHECK(fixture.Runtime().EngineEventSubscriptions() == ListenerEvents);
    auto second = fixture.SpawnListener();
    REQUIRE(second);
    CHECK(fixture.Runtime().EngineEventSubscriptions() == ListenerEvents);
    CHECK(fixture.Runtime().EngineEventRepairs() == 0);

    EventBeacon* beacon = fixture.Raw();
    REQUIRE(beacon != nullptr);
    int32 native = 0;
    REQUIRE(beacon->scored.TryAddLambda([&native](int32 amount) noexcept { native += amount; }));
    beacon->scored.Broadcast(fixture.Context(), 5);
    CHECK(native == 5);
    CHECK(fixture.IntIs(first.Value(), TotalId, 0));
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(first.Value(), TotalId, 5));
    CHECK(fixture.IntIs(second.Value(), TotalId, 5));
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(first.Value(), TotalId, 5));

    String label(fixture.allocator);
    REQUIRE(label.TryAssign("hi"));
    beacon->tagged.Broadcast(fixture.Context(), label, BeaconMood::Alert);
    beacon->pinged.Broadcast(fixture.Context());
    beacon->linked.Broadcast(fixture.Context(), WeakObjectRef<EventBeacon>());
    beacon->linked.Broadcast(fixture.Context(), WeakObjectRef<EventBeacon>(fixture.Beacon()));
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(first.Value(), LabeledId, 1));
    CHECK(fixture.IntIs(first.Value(), FeelingId, 2));
    CHECK(fixture.IntIs(second.Value(), FeelingId, 2));
    CHECK(fixture.IntIs(first.Value(), PingsId, 1));
    CHECK(fixture.IntIs(first.Value(), LinkedNullId, 1));
    CHECK(fixture.IntIs(first.Value(), LinkedSeenId, 1));
    CHECK(fixture.Runtime().DroppedEngineEvents() == 0);

    // 구독자 하나가 사라져도 구독은 그대로, 둘 다 사라지면 0이다.
    REQUIRE(fixture.world->DestroyActor(first.Value()));
    REQUIRE(fixture.Tick());
    CHECK(fixture.Runtime().EngineEventSubscriptions() == ListenerEvents);
    beacon->scored.Broadcast(fixture.Context(), 2);
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(second.Value(), TotalId, 7));
    REQUIRE(fixture.world->DestroyActor(second.Value()));
    REQUIRE(fixture.Tick());
    CHECK(fixture.Runtime().EngineEventSubscriptions() == 0);
    CHECK(beacon->scored.IsBound()); // C++ 구독자는 남는다
}

// 살아 있는 발행자의 Clear는 다음 경계에 다시 구독하고, 발행자 파괴는 이월 항목을 먼저 전달한 뒤
// 연결을 지운다.
TEST(ScriptWorldEvents_PublisherClearAndDestroy) {
    Fixture fixture;
    REQUIRE(fixture.prepared);
    auto listener = fixture.SpawnListener();
    REQUIRE(listener);
    EventBeacon* beacon = fixture.Raw();
    REQUIRE(beacon != nullptr);

    beacon->scored.Clear();
    CHECK(fixture.Runtime().EngineEventRepairs() == 1);
    beacon->scored.Broadcast(fixture.Context(), 100); // 수리 대기 동안의 발행은 놓친다(한계)
    REQUIRE(fixture.Tick());
    CHECK(fixture.Runtime().EngineEventRepairs() == 0);
    CHECK(fixture.Runtime().EngineEventSubscriptions() == ListenerEvents);
    CHECK(fixture.IntIs(listener.Value(), TotalId, 0));
    beacon->scored.Broadcast(fixture.Context(), 4);
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(listener.Value(), TotalId, 4));

    // 발행 뒤 파괴: 다음 단계가 이월 항목을 전달하고 그 진입 끝에 연결을 지운다. 논리 파괴의
    // 정리는 이벤트를 비운 뒤 파괴를 요청한다(EventReflection ED8 — World Actor·Component 파괴
    // 정리와 같은 순서).
    beacon->scored.Broadcast(fixture.Context(), 3);
    fixture.ClearBeacon(*beacon);
    REQUIRE(fixture.world->Objects().RequestDestroy(fixture.world->Access(), fixture.Beacon()));
    CHECK(fixture.Runtime().EngineEventRepairs() == ListenerEvents);
    // 단계가 아닌 수명 진입(Spawn)이 끝나도 이월 항목이 남은 발행자의 연결은 지우지 않는다(리뷰
    // M1).
    auto late = fixture.SpawnListener(false);
    REQUIRE(late);
    CHECK(fixture.Runtime().EngineEventSubscriptions() == ListenerEvents);
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(listener.Value(), TotalId, 7));
    CHECK(fixture.Runtime().EngineEventSubscriptions() == 0);
    CHECK(fixture.Runtime().EngineEventRepairs() == 0);
}

// 발행자가 Busy인 동안(encode 고정 — 쓰기 Borrow 거부) 생긴 연결은 수리 대기였다가 다음 스크립트
// 단계 경계에 구독한다.
TEST(ScriptWorldEvents_BusyPublisherRepairs) {
    Fixture fixture;
    REQUIRE(fixture.prepared);
    ObjectHandle listener;
    {
        // encode 고정 중인 발행자의 쓰기 Borrow는 Busy다(구독 = Event 쓰기).
        auto held =
            fixture.world->Objects().PinForEncode(fixture.world->Access(), fixture.Beacon());
        REQUIRE(held);
        auto spawned = fixture.SpawnListener();
        REQUIRE(spawned);
        listener = spawned.Value();
        CHECK(fixture.Runtime().EngineEventRepairs() == ListenerEvents);
    }

    REQUIRE(fixture.Tick());
    CHECK(fixture.Runtime().EngineEventRepairs() == 0);
    EventBeacon* beacon = fixture.Raw();
    REQUIRE(beacon != nullptr);
    beacon->scored.Broadcast(fixture.Context(), 6);
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(listener, TotalId, 6));
}

// 함수 매개변수와 같은 형식 표의 인자(d1b2): 엔진 struct는 struct 버퍼, 수학 값은 성분, Optional
// 수·문자열은 있음·없음으로 handler에 온다.
TEST(ScriptWorldEvents_WideArguments) {
    Fixture fixture;
    REQUIRE(fixture.prepared);
    auto listener = fixture.SpawnListener();
    REQUIRE(listener);
    CHECK(fixture.Runtime().EngineEventSubscriptions() == ListenerEvents);
    EventBeacon* beacon = fixture.Raw();
    REQUIRE(beacon != nullptr);

    ScriptExposurePair pair;
    pair.fixed = 3;
    pair.open = 4;
    pair.hidden = 99; // 노출하지 않은 멤버는 VM 값에 없다
    beacon->paired.Broadcast(fixture.Context(), pair);
    beacon->moved.Broadcast(fixture.Context(), Vec3d{1.5, 0.25, -2.0});
    beacon->limited.Broadcast(fixture.Context(), Optional<int32>(7));
    beacon->limited.Broadcast(fixture.Context(), Optional<int32>());
    String memo(fixture.allocator);
    REQUIRE(memo.TryAssign("memo"));
    Optional<String> note(Move(memo));
    beacon->noted.Broadcast(fixture.Context(), note);
    beacon->noted.Broadcast(fixture.Context(), Optional<String>());
    REQUIRE(fixture.Tick());

    CHECK(fixture.IntIs(listener.Value(), PairSumId, 304));
    CHECK(fixture.IntIs(listener.Value(), MovesId, 1));
    CHECK(fixture.IntIs(listener.Value(), LimitId, 1007));
    CHECK(fixture.IntIs(listener.Value(), NotesId, 11));
    CHECK(fixture.Runtime().DroppedEngineEvents() == 0);
}

// 엔진 Event 대기(d1b1): Start에서 `await Source.Pinged`로 정지한 실행은 연결(`on Source.Pinged`)과
// 같은 엔진 구독을 쓰고, C++ 발행이 다음 단계에 연결과 대기를 함께 깨운다. 발행자 정리·파괴는
// 기다리는 실행을 취소하고 구독이 0이 된다.
TEST(ScriptWorldEvents_AwaitEngineEvent) {
    Fixture fixture;
    REQUIRE(fixture.prepared);
    auto waiter = fixture.SpawnListener(true, WaiterType);
    REQUIRE(waiter);
    REQUIRE(fixture.Tick()); // Start(Listen)가 정지한다
    sparks::VmSession& vm = fixture.Runtime().Session();
    CHECK(vm.SuspendedCount() == 1);
    CHECK(fixture.Runtime().EngineEventSubscriptions() == 1);

    EventBeacon* beacon = fixture.Raw();
    REQUIRE(beacon != nullptr);
    beacon->pinged.Broadcast(fixture.Context());
    CHECK(fixture.IntIs(waiter.Value(), WokeId, 0));
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(waiter.Value(), WokeId, 1));
    CHECK(fixture.IntIs(waiter.Value(), WaiterPingsId, 1));
    CHECK(vm.SuspendedCount() == 1); // 다시 기다린다
    CHECK(fixture.Runtime().EngineEventSubscriptions() == 1);

    // 발행자 정리·파괴: 대기가 실패해 실행이 취소되고 구독이 없다.
    fixture.ClearBeacon(*beacon);
    REQUIRE(fixture.world->Objects().RequestDestroy(fixture.world->Access(), fixture.Beacon()));
    REQUIRE(fixture.Tick());
    CHECK(vm.SuspendedCount() == 0);
    CHECK(fixture.Runtime().EngineEventSubscriptions() == 0);
    CHECK(fixture.Runtime().EngineEventRepairs() == 0);
    CHECK(fixture.IntIs(waiter.Value(), WokeId, 1));
}

// 발행자가 Busy인 동안 등록한 대기는 수리 대기였다가 다음 경계에 구독하고, 그 뒤 발행이 깨운다.
TEST(ScriptWorldEvents_AwaitBusyPublisher) {
    Fixture fixture;
    REQUIRE(fixture.prepared);
    ObjectHandle waiter;
    {
        auto held =
            fixture.world->Objects().PinForEncode(fixture.world->Access(), fixture.Beacon());
        REQUIRE(held);
        auto spawned = fixture.SpawnListener(true, WaiterType);
        REQUIRE(spawned);
        waiter = spawned.Value();
        // Start의 대기 등록이 Busy인 같은 칸(연결의 수리 대기)을 함께 쓴다 — 수리 경계에서도
        // 아직 Busy다.
        REQUIRE(fixture.Tick());
        CHECK(fixture.Runtime().EngineEventRepairs() == 1);
        CHECK(fixture.Runtime().Session().SuspendedCount() == 1);
    }

    REQUIRE(fixture.Tick());
    CHECK(fixture.Runtime().EngineEventRepairs() == 0);
    CHECK(fixture.Runtime().EngineEventSubscriptions() == 1);
    EventBeacon* beacon = fixture.Raw();
    REQUIRE(beacon != nullptr);
    beacon->pinged.Broadcast(fixture.Context());
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(waiter, WokeId, 1));
}

} // namespace script_world_event_tests_file
