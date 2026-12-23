#include <Base/InitializerList.h>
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
#include <ScriptWorld/ScriptWorldSystem.generated.h>
#include <ScriptWorld/Tests/ScriptWorldTestSupport.h>
#include <ScriptWorldTestFixtures/ScriptSystemFirst.generated.h>
#include <ScriptWorldTestFixtures/ScriptSystemRecorder.h>
#include <ScriptWorldTestFixtures/ScriptSystemSecond.generated.h>
#include <ScriptWorldTestFixtures/ScriptWorldTestFixtures.module.generated.h>
#include <TestSupport/Test.h>
#include <World/World.h>
#include <stdio.h>

// `World.System<T>()` 시험이다(Docs/Design/ScriptRuntime/15-EI3f.ko.md 19.16절).
using namespace rocks;
using namespace rocks::test::script_runtime;
using namespace rocks::test::script_world;
using script_world_fixture::ScriptSystemCall;
using script_world_fixture::ScriptSystemFirst;
using script_world_fixture::ScriptSystemRecorder;
using script_world_fixture::ScriptSystemSecond;
namespace script_world_system_tests_file {

namespace {

constexpr usize SchemaBytes = 4096;
constexpr double Frame = 1.0 / 60.0;

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true },
{ "name": "ScriptSystemAsker", "id": @{ScriptSystemAsker}, "kind": "object", "base": "Actor", "scriptExtensible": true, "functions": [
  { "name": "ReceiveAsk", "id": @{ScriptSystemAsker:ReceiveAsk}, "overridable": true, "returns": "int32" } ] },
{ "name": "ScriptWorldSystem", "id": @{ScriptWorldSystem}, "kind": "object" },
{ "name": "ScriptSystemFirst", "id": @{ScriptSystemFirst}, "kind": "object", "base": "ScriptWorldSystem", "events": [
  { "name": "Framed", "id": @{ScriptSystemFirst.framed} } ], "functions": [
  { "name": "Bump", "id": @{ScriptSystemFirst:Bump}, "returns": "int32" },
  { "name": "Ask", "id": @{ScriptSystemFirst:Ask}, "parameters": [ { "name": "asker", "type": "ScriptSystemAsker?" } ], "returns": "int32" },
  { "name": "RequestFrame", "id": @{ScriptSystemFirst:RequestFrame} } ] },
{ "name": "ScriptSystemSecond", "id": @{ScriptSystemSecond}, "kind": "object", "base": "ScriptWorldSystem", "functions": [
  { "name": "IsBound", "id": @{ScriptSystemSecond:IsBound}, "returns": "bool", "pure": true } ] },
{ "name": "World", "id": @{ScriptWorldContext}, "kind": "object", "functions": [
  { "name": "System", "id": @{ScriptWorldContext:System}, "typeParameters": [ { "name": "T", "constraint": "ScriptWorldSystem" } ], "returns": "T", "pure": true } ] }
] })";

constexpr StringView Program = R"(class Visitor : Actor {
    var Seen: int32 = 0;

    on Start() {
        Seen = World.System<ScriptSystemFirst>().Bump();
        if (!World.System<ScriptSystemSecond>().IsBound()) {
            Seen = -1;
        }
    }
}

class Listener : Actor {
    var Frames: int32 = 0;

    async fn Listen() {
        let first = World.System<ScriptSystemFirst>();
        first.RequestFrame();
        await first.Framed;
        Frames = Frames + 1;
    }

    on Start() {
        Launch(Listen());
    }
}

// 만들 수 없는 추상 기반을 얻으려 하면 그 줄에서 멈춘다.
class Baser : Actor {
    fn Take(system: ScriptWorldSystem): ScriptWorldSystem {
        _ = World.System<ScriptSystemFirst>().Bump();
        return system;
    }

    on Start() {
        _ = Take(World.System<ScriptWorldSystem>());
    }
}

// 재정의가 부르는 중인 같은 객체를 다시 부른다.
class Echo : ScriptSystemAsker {
    var Answer: int32 = 0;

    override fn ReceiveAsk(): int32 {
        return World.System<ScriptSystemFirst>().Bump();
    }

    on Start() {
        let first = World.System<ScriptSystemFirst>();
        _ = first.Bump();
        Answer = first.Ask(this);
    }
}
)";

constexpr TypeId VisitorType{0, 0xB01};
constexpr TypeId ListenerType{0, 0xB02};
constexpr TypeId EchoType{0, 0xB03};
constexpr TypeId BaserType{0, 0xB04};
constexpr Guid SeenId{0, 0xB11};
constexpr Guid FramesId{0, 0xB12};
constexpr Guid AnswerId{0, 0xB13};

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Visitor", "id": "00000000000000000000000000000b01", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Listener", "id": "00000000000000000000000000000b02", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Echo", "id": "00000000000000000000000000000b03", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Baser", "id": "00000000000000000000000000000b04", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Visitor.Seen", "id": "00000000000000000000000000000b11", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Listener.Frames", "id": "00000000000000000000000000000b12", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Echo.Answer", "id": "00000000000000000000000000000b13", "aliases": [], "retired": false }
] })json";

const WorldSubsystemType ScriptOnly[] = {ScriptWorldSubsystem::Type()};

// 타입·컴파일·session과 놀이를 시작한 World 한 벌이다. number는 함께 사는 World마다 다르다.
struct Fixture {
    explicit Fixture(uint64 number = 1) noexcept
        : types(allocator), modules(types, allocator), schema(allocator), compiled(allocator),
          session(allocator), reason(allocator) {
        ready = Open(number);
    }

    ~Fixture() {
        Close();
        CHECK(modules.Unregister().IsOk());
    }

    void Close() noexcept {
        if (!world) {
            return;
        }

        CHECK(world->Shutdown().IsOk());
        if (session.BoundWorld() == world.Get()) {
            CHECK(session.EndWorld(*world).IsOk());
        }

        world.Reset();
    }

    bool Open(uint64 number) noexcept {
        if (!RegisterScriptWorldTypes(modules) ||
            !generated::ScriptWorldTestFixtures::RegisterModuleTypes(modules)) {
            return FailWith("register", "types");
        }

        if (!ExpandSchema(types, Span<const NamedTypeId>(), SchemaText, schema)) {
            return FailWith("schema", schema.View());
        }

        const sparks::BytecodeModule* const module =
            compiled.Build(schema.View(), Program, "Main.spark", Manifest);
        if (module == nullptr) {
            return FailWith("compile", compiled.FirstDiagnostic());
        }

        if (!session.AddModule(*module, reason)) {
            return FailWith("module", reason.View());
        }

        WorldDesc desc;
        desc.name = "ScriptSystems";
        desc.context = {0x5359534dull, number};
        desc.timeStep = {Frame, 0.25, 8};
        desc.subsystems = ScriptOnly;
        desc.kind = WorldKind::Game;
        desc.outerSubsystems = {&FindSession, &session};
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!created) {
            return FailWith("world", ErrorCodeName(created.Error()));
        }

        world = Move(created.Value());
        return world->Initialize().IsOk() && world->BeginPlay().IsOk();
    }

    ObjectHandle System(TypeId type) noexcept {
        return world->GetSubsystem<ScriptWorldSubsystem>()->FindOrCreateSystem(type);
    }

    bool Tick(int count = 1) noexcept {
        for (int index = 0; index < count; ++index) {
            if (!world->Tick(Frame)) {
                return false;
            }
        }

        return true;
    }

    ObjectHandle Spawn(TypeId type) noexcept {
        auto actor = world->SpawnActorDeferred(type);
        return actor && world->FinishSpawning(actor.Value()) ? actor.Value() : ObjectHandle{};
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
    ScriptSession session;
    StringBuilder<256> reason;
    UniquePtr<World> world;
    bool ready = false;
};

} // namespace

// World마다 클래스 하나에 객체 하나다. C++도 같은 객체를 얻는다.
TEST(ScriptWorldSystem_OneObjectPerWorld) {
    Logs logs;
    Fixture one(1);
    Fixture other(2);
    REQUIRE(one.ready && other.ready);
    const ObjectHandle early = one.Spawn(VisitorType);
    const ObjectHandle late = one.Spawn(VisitorType);
    const ObjectHandle apart = other.Spawn(VisitorType);
    REQUIRE(!early.IsNull() && !late.IsNull() && !apart.IsNull());
    REQUIRE(one.Tick() && other.Tick());
    CHECK(one.IntIs(early, SeenId, 1) && one.IntIs(late, SeenId, 2));
    CHECK(other.IntIs(apart, SeenId, 1));

    const ObjectHandle first = one.System(TypeIdOf<ScriptSystemFirst>());
    CHECK(!first.IsNull() && one.System(TypeIdOf<ScriptSystemFirst>()) == first);
    const ObjectHandle second = one.System(TypeIdOf<ScriptSystemSecond>());
    CHECK(!second.IsNull() && !(second == first));
    CHECK(logs.Warnings() == 0);
}

// 추상 기반은 만들지 못한다.
TEST(ScriptWorldSystem_AbstractBaseFails) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.ready);
    CHECK(fixture.System(TypeIdOf<ScriptWorldSystem>()).IsNull());
    CHECK(logs.Errors() == 1 && logs.Contains("could not create the script world system"));
}

// 스크립트가 얻으려 하면 null을 줄 수 없는 함수의 계약 위반이라 뒤가 돌지 않는다.
TEST(ScriptWorldSystem_AbstractBaseStopsTheScript) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.ready && !fixture.Spawn(BaserType).IsNull() && fixture.Tick());
    CHECK(logs.Contains("could not create the script world system") && logs.Errors() >= 2);
    const auto bumps = fixture.world->With<ScriptSystemFirst>(
        fixture.System(TypeIdOf<ScriptSystemFirst>()),
        [](const ScriptSystemFirst& first) noexcept { return first.Bump(); });
    CHECK(bumps && bumps.Value() == 1);
}

// 묶지 못한 객체는 주지 않고, 다음에 얻을 때 새로 만든다.
TEST(ScriptWorldSystem_FailedBindingIsRetried) {
    Logs logs;
    ScriptSystemRecorder recorder;
    Fixture fixture;
    REQUIRE(fixture.ready);
    recorder.failFirstBinding = true;
    CHECK(fixture.System(TypeIdOf<ScriptSystemFirst>()).IsNull());
    CHECK(logs.Errors() == 1 && logs.Contains("could not start the script world system"));
    REQUIRE(recorder.count == 2);
    CHECK(recorder.calls[0] == ScriptSystemCall::FirstBound);
    CHECK(recorder.calls[1] == ScriptSystemCall::FirstReleased);
    recorder.Clear();
    REQUIRE(fixture.Tick() && recorder.count == 0);
    CHECK(!fixture.System(TypeIdOf<ScriptSystemFirst>()).IsNull());
    REQUIRE(fixture.Tick() && recorder.count == 2);
    CHECK(recorder.calls[1] == ScriptSystemCall::FirstFrame);
    CHECK(logs.Errors() == 1);
}

// 만든 순으로 프레임마다 부르고(일시 정지 중에도), World가 끝나면 거꾸로 놓는다.
TEST(ScriptWorldSystem_FramesAndRelease) {
    ScriptSystemRecorder recorder;
    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Tick());
    CHECK(recorder.count == 0);
    REQUIRE(!fixture.System(TypeIdOf<ScriptSystemSecond>()).IsNull());
    REQUIRE(!fixture.System(TypeIdOf<ScriptSystemFirst>()).IsNull());
    REQUIRE(recorder.count == 2);
    CHECK(recorder.calls[0] == ScriptSystemCall::SecondBound);
    CHECK(recorder.calls[1] == ScriptSystemCall::FirstBound);

    for (const bool paused : {false, true}) {
        recorder.Clear();
        fixture.world->SetPaused(paused);
        REQUIRE(fixture.Tick() && recorder.count == 2);
        CHECK(recorder.calls[0] == ScriptSystemCall::SecondFrame);
        CHECK(recorder.calls[1] == ScriptSystemCall::FirstFrame);
    }

    recorder.Clear();
    fixture.Close();
    CHECK(recorder.CountOf(ScriptSystemCall::FirstReleased) == 1);
    CHECK(recorder.CountOf(ScriptSystemCall::SecondReleased) == 1);
    // 놓은 객체에는 World가 없고, 놓는 동안에는 새로 만들지 않는다.
    CHECK(recorder.CountOf(ScriptSystemCall::FirstBound) == 0);
    REQUIRE(recorder.count >= 3);
    CHECK(recorder.calls[recorder.count - 3] == ScriptSystemCall::FirstReleased);
    CHECK(recorder.calls[recorder.count - 2] == ScriptSystemCall::SecondReleased);
    CHECK(recorder.calls[recorder.count - 1] == ScriptSystemCall::FirstUnbound);
}

// OnFrame 안에서 만든 객체는 다음 프레임부터 부른다.
TEST(ScriptWorldSystem_CreatedInAFrameWaitsForTheNext) {
    ScriptSystemRecorder recorder;
    Fixture fixture;
    REQUIRE(fixture.ready && !fixture.System(TypeIdOf<ScriptSystemSecond>()).IsNull());
    recorder.Clear();
    recorder.createFirstInFrame = true;
    REQUIRE(fixture.Tick() && recorder.count == 2);
    CHECK(recorder.calls[0] == ScriptSystemCall::SecondFrame);
    CHECK(recorder.calls[1] == ScriptSystemCall::FirstBound);
    recorder.Clear();
    REQUIRE(fixture.Tick() && recorder.count == 2);
    CHECK(recorder.calls[0] == ScriptSystemCall::SecondFrame);
    CHECK(recorder.calls[1] == ScriptSystemCall::FirstFrame);
}

// OnFrame이 발행한 event를 기다리던 스크립트가 같은 프레임에 받는다.
TEST(ScriptWorldSystem_FrameEventWakesTheScript) {
    constexpr int WatchedFrames = 4;
    Logs logs;
    uint32 sent = 0;
    Fixture fixture;
    REQUIRE(fixture.ready);
    const ObjectHandle listener = fixture.Spawn(ListenerType);
    REQUIRE(!listener.IsNull());
    const auto counted = fixture.world->With<ScriptSystemFirst>(
        fixture.System(TypeIdOf<ScriptSystemFirst>()), [&sent](ScriptSystemFirst& first) noexcept {
            return first.framed.TryAddLambda([&sent]() noexcept { ++sent; }).IsOk();
        });
    REQUIRE(counted && counted.Value());
    CHECK(fixture.IntIs(listener, FramesId, 0));
    for (int frame = 0; frame < WatchedFrames; ++frame) {
        REQUIRE(fixture.Tick());
        CHECK(fixture.IntIs(listener, FramesId, sent));
    }

    CHECK(sent == 1 && logs.Warnings() == 0);
}

// 함수가 부른 재정의가 같은 객체를 다시 부른다.
TEST(ScriptWorldSystem_CanBeCalledAgainInsideACall) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.ready);
    const ObjectHandle echo = fixture.Spawn(EchoType);
    REQUIRE(!echo.IsNull() && fixture.Tick());
    // 재정의가 돌려준 2에 그때의 횟수 2를 더한다.
    CHECK(fixture.IntIs(echo, AnswerId, 4));
    CHECK(logs.Warnings() == 0);
}

} // namespace script_world_system_tests_file
