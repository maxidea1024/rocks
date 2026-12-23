#include "InitStateTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Text/StringBuilder.h>
#include <GameplayInteractions/Tests/InteractionScriptSession.h>
#include <ModularGameplay/ActorExtensionReceiver.h>
#include <ModularGameplay/Script/ActorExtensionSystem.generated.h>
#include <ModularGameplay/Script/ActorExtensionSystem.h>
#include <Object/PropertyPath.h>
#include <ScriptRuntime/Tests/NamedProgramTestSupport.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <World/Actor.generated.h>
#include <World/World.h>

// Sparks가 쓰는 ActorExtensionSystem의 시험이다(Docs/Design/ModularGameplay 4.7절, MG4).
namespace rocks::test::extension_script_tests_file {

using namespace init_state;
using interaction_test::InteractionScriptSession;

namespace {

// 이 객체를 쓰는 Sparks에 보이는 것이다. 생성한 schema와 같고 쓰지 않는 멤버만 뺐다.
constexpr StringView ExtensionScriptSchema =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true },
{ "name": "ScriptWorldSystem", "id": @{ScriptWorldSystem}, "kind": "object" },
{ "name": "World", "id": @{ScriptWorldContext}, "kind": "object", "functions": [
  { "name": "System", "id": @{ScriptWorldContext:System}, "typeParameters": [ { "name": "T", "constraint": "ScriptWorldSystem" } ], "returns": "T", "pure": true } ] },
{ "name": "InitStateWait", "id": @{InitStateWait}, "kind": "object", "events": [
  { "name": "Finished", "id": @{InitStateWait.finished} } ], "functions": [
  { "name": "IsFinished", "id": @{InitStateWait:IsFinished}, "returns": "bool", "pure": true },
  { "name": "HasReached", "id": @{InitStateWait:HasReached}, "returns": "bool", "pure": true },
  { "name": "Cancel", "id": @{InitStateWait:Cancel} } ] },
{ "name": "ActorExtensionSystem", "id": @{ActorExtensionSystem}, "kind": "object", "base": "ScriptWorldSystem", "events": [
  { "name": "InitStateChanged", "id": @{ActorExtensionSystem.initStateChanged}, "parameters": [ { "name": "actor", "type": "Actor?" }, { "name": "feature", "type": "string" }, { "name": "implementer", "type": "Object?" }, { "name": "state", "type": "Tag?" } ] },
  { "name": "ExtensionEventSent", "id": @{ActorExtensionSystem.extensionEventSent}, "parameters": [ { "name": "actor", "type": "Actor?" }, { "name": "tag", "type": "Tag?" } ] } ], "functions": [
  { "name": "AddReceiver", "id": @{ActorExtensionSystem:AddReceiver}, "parameters": [ { "name": "actor", "type": "Actor?" } ], "returns": "bool" },
  { "name": "RemoveReceiver", "id": @{ActorExtensionSystem:RemoveReceiver}, "parameters": [ { "name": "actor", "type": "Actor?" } ], "returns": "bool" },
  { "name": "IsReceiver", "id": @{ActorExtensionSystem:IsReceiver}, "parameters": [ { "name": "actor", "type": "Actor?" } ], "returns": "bool", "pure": true },
  { "name": "SendEvent", "id": @{ActorExtensionSystem:SendEvent}, "parameters": [ { "name": "actor", "type": "Actor?" }, { "name": "tag", "type": "Tag?" } ], "returns": "bool" },
  { "name": "RegisterInitState", "id": @{ActorExtensionSystem:RegisterInitState}, "parameters": [ { "name": "state", "type": "Tag?" }, { "name": "after", "type": "Tag?" } ], "returns": "bool" },
  { "name": "IsAtOrAfter", "id": @{ActorExtensionSystem:IsAtOrAfter}, "parameters": [ { "name": "state", "type": "Tag?" }, { "name": "relative", "type": "Tag?" } ], "returns": "bool", "pure": true },
  { "name": "RegisterFeature", "id": @{ActorExtensionSystem:RegisterFeature}, "parameters": [ { "name": "actor", "type": "Actor?" }, { "name": "feature", "type": "string" }, { "name": "implementer", "type": "Object?" } ], "returns": "bool" },
  { "name": "ChangeInitState", "id": @{ActorExtensionSystem:ChangeInitState}, "parameters": [ { "name": "actor", "type": "Actor?" }, { "name": "feature", "type": "string" }, { "name": "implementer", "type": "Object?" }, { "name": "state", "type": "Tag?" } ], "returns": "bool" },
  { "name": "RemoveFeatures", "id": @{ActorExtensionSystem:RemoveFeatures}, "parameters": [ { "name": "actor", "type": "Actor?" }, { "name": "implementer", "type": "Object?" } ], "returns": "bool" },
  { "name": "InitState", "id": @{ActorExtensionSystem:InitState}, "parameters": [ { "name": "actor", "type": "Actor?" }, { "name": "feature", "type": "string" } ], "returns": "Tag?", "pure": true },
  { "name": "HasReached", "id": @{ActorExtensionSystem:HasReached}, "parameters": [ { "name": "actor", "type": "Actor?" }, { "name": "feature", "type": "string" }, { "name": "state", "type": "Tag?" } ], "returns": "bool", "pure": true },
  { "name": "WaitForInitState", "id": @{ActorExtensionSystem:WaitForInitState}, "parameters": [ { "name": "actor", "type": "Actor?" }, { "name": "feature", "type": "string" }, { "name": "state", "type": "Tag?" } ], "returns": "InitStateWait?" },
  { "name": "HaveAllReached", "id": @{ActorExtensionSystem:HaveAllReached}, "parameters": [ { "name": "actor", "type": "Actor?" }, { "name": "state", "type": "Tag?" }, { "name": "excluding", "type": "string" } ], "returns": "bool", "pure": true },
  { "name": "Implementer", "id": @{ActorExtensionSystem:Implementer}, "parameters": [ { "name": "actor", "type": "Actor?" }, { "name": "feature", "type": "string" } ], "returns": "Object?", "pure": true } ] }
] })";

constexpr StringView ScriptText =
    R"spark(open class Checker : Actor {
    var Checks: int32 = 0;
    // 처음 틀린 확인의 번호다. 0이면 모두 맞았다.
    var Failed: int32 = 0;

    fn Expect(ok: bool) {
        Checks = Checks + 1;
        if (!ok && Failed == 0) {
            Failed = Checks;
        }
    }
}

class Stateful : Checker {
    on Start() {
        let extensions = World.System<ActorExtensionSystem>();
        let one = Tag("Test.InitState.One");
        let two = Tag("Test.InitState.Two");
        let three = Tag("Test.InitState.Three");
        Expect(extensions.IsAtOrAfter(two, one));
        Expect(!extensions.IsAtOrAfter(one, two));
        Expect(extensions.IsAtOrAfter(one, null));
        Expect(extensions.InitState(this, "Cam") == null);
        Expect(!extensions.HaveAllReached(this, null, ""));
        Expect(extensions.RegisterFeature(this, "Cam", this));
        Expect(extensions.InitState(this, "Cam") == null);
        Expect(extensions.Implementer(this, "Cam") == this);
        Expect(extensions.Implementer(this, "Nothing") == null);
        Expect(extensions.ChangeInitState(this, "Cam", this, two));
        Expect(extensions.InitState(this, "Cam") == two);
        Expect(extensions.HasReached(this, "Cam", one));
        Expect(!extensions.HasReached(this, "Cam", three));
        Expect(!extensions.HasReached(this, "Nothing", one));
        Expect(extensions.HaveAllReached(this, two, ""));
        Expect(extensions.RegisterFeature(this, "Gun", null));
        Expect(!extensions.HaveAllReached(this, two, ""));
        Expect(extensions.HaveAllReached(this, two, "Gun"));
        // 이름은 대소문자를 가리지 않는다.
        Expect(extensions.HasReached(this, "CAM", two));
        Expect(extensions.RemoveFeatures(this, this));
        Expect(extensions.InitState(this, "Cam") == null);
        Expect(!extensions.HasReached(null, "Cam", one));
    }
}

class Ordering : Checker {
    on Start() {
        let extensions = World.System<ActorExtensionSystem>();
        let one = Tag("Test.InitState.One");
        let two = Tag("Test.InitState.Two");
        let stranger = Tag("Test.InitState.Stranger");
        Expect(extensions.RegisterInitState(stranger, one));
        Expect(!extensions.RegisterInitState(stranger, one));
        Expect(!extensions.RegisterInitState(stranger, null));
        Expect(extensions.IsAtOrAfter(stranger, one));
        Expect(extensions.IsAtOrAfter(two, stranger));
        Expect(!extensions.IsAtOrAfter(one, stranger));
    }
}

class Receiving : Checker {
    on Start() {
        let extensions = World.System<ActorExtensionSystem>();
        Expect(!extensions.IsReceiver(this));
        Expect(!extensions.SendEvent(this, Tag("Test.InitState.One")));
        Expect(extensions.AddReceiver(this));
        Expect(!extensions.AddReceiver(this));
        Expect(extensions.IsReceiver(this));
        Expect(extensions.SendEvent(this, Tag("Test.InitState.One")));
        Expect(extensions.ChangeInitState(this, "Cam", this, Tag("Test.InitState.One")));
        Expect(extensions.RemoveReceiver(this));
        Expect(!extensions.RemoveReceiver(this));
        Expect(extensions.InitState(this, "Cam") == null);
        Expect(!extensions.AddReceiver(null));
    }
}

// 잘못된 인자다. 모두 거짓이고 Warning이 하나씩 남는다.
class Careless : Checker {
    on Start() {
        let extensions = World.System<ActorExtensionSystem>();
        Expect(!extensions.RegisterFeature(this, "", this));
        Expect(!extensions.ChangeInitState(this, "Cam", this, null));
        Expect(!extensions.SendEvent(this, null));
        Expect(!extensions.RemoveFeatures(this, null));
        Expect(!extensions.RegisterInitState(null, null));
    }
}

class Watcher : Actor {
    var Source: ActorExtensionSystem? = null;
    var Target: Actor? = null;
    var Twos: int32 = 0;
    var Others: int32 = 0;
    var Arrivals: int32 = 0;
    var Departures: int32 = 0;
    var Pings: int32 = 0;

    on Source.InitStateChanged(actor: Actor?, feature: string, _: Object?, state: Tag?) {
        if (actor == Target && feature == "A" && state == Tag("Test.InitState.Two")) {
            Twos = Twos + 1;
        } else {
            Others = Others + 1;
        }
    }

    on Source.ExtensionEventSent(actor: Actor?, tag: Tag?) {
        if (tag == Tag("ActorExtension.ReceiverAdded")) {
            Arrivals = Arrivals + 1;
        } else if (tag == Tag("ActorExtension.ReceiverRemoved")) {
            Departures = Departures + 1;
        } else if (actor == Target && tag == Tag("Test.InitState.Four")) {
            Pings = Pings + 1;
        }
    }
}

// 알림 안에서 상태를 이어서 바꾸고 수신을 그만두게 한다.
class Reactor : Actor {
    var Source: ActorExtensionSystem? = null;
    var Calls: int32 = 0;

    on Source.InitStateChanged(actor: Actor?, feature: string, implementer: Object?, state: Tag?) {
        Calls = Calls + 1;
        let extensions = World.System<ActorExtensionSystem>();
        if (state == Tag("Test.InitState.One") && implementer == null) {
            _ = extensions.ChangeInitState(actor, feature, this, Tag("Test.InitState.Two"));
        } else if (state == Tag("Test.InitState.Two") && implementer == this) {
            _ = extensions.RemoveReceiver(actor);
        }
    }
}

// 다른 기능이 이를 때까지 기다린 뒤 자기 상태를 옮긴다.
class Follower : Actor {
    var Target: Actor? = null;
    // 0이 아니면 바로 그만둔다.
    var Quits: int32 = 0;
    // 1은 기다리는 중, 2는 이르렀음, 3은 이르지 못하고 끝남, 4는 시작하지 못함이다.
    var State: int32 = 0;

    async fn Follow() {
        State = 4;
        let extensions = World.System<ActorExtensionSystem>();
        if (let wait = extensions.WaitForInitState(Target, "A", Tag("Test.InitState.Three"))) {
            State = 1;
            if (Quits != 0) {
                wait.Cancel();
            }

            await wait.Finished;
            State = 3;
            if (wait?.HasReached() ?? false) {
                State = 2;
                _ = World.System<ActorExtensionSystem>().ChangeInitState(Target, "B", this, Tag("Test.InitState.One"));
            }
        }
    }

    on Start() {
        Launch(Follow());
    }
}
)spark";

constexpr StringView ScriptNames[] = {
    "Checker",        "Checker.Checks", "Checker.Failed", "Stateful",           "Ordering",
    "Receiving",      "Careless",       "Watcher",        "Watcher.Source",     "Watcher.Target",
    "Watcher.Twos",   "Watcher.Others", "Watcher.Pings",  "Watcher.Departures", "Watcher.Arrivals",
    "Reactor",        "Reactor.Source", "Reactor.Calls",  "Follower",           "Follower.Target",
    "Follower.Quits", "Follower.State"};

constexpr script_runtime::NamedProgram Program{ScriptText, ScriptNames};

// Follower.State의 값이다.
enum class Following : uint8 {
    Waiting = 1,
    Reached,
    Ended,
    NotStarted
};

// 프로그램을 붙인 게임이다. 컴파일한 모듈은 게임보다 오래 산다.
struct ScriptGame {
    ScriptGame() noexcept : compiled(allocator) {
        static const EngineSubsystemType engineTypes[] = {
            MakeSubsystemType<EngineSubsystem, InteractionScriptSession>("ExtensionScripts")};
        static const WorldSubsystemType worldTypes[] = {ScriptWorldSubsystem::Type()};
        game.config.subsystems = engineTypes;
        game.game.worldSubsystems = worldTypes;
    }

    bool Begin() noexcept {
        if (!game.Begin()) {
            return false;
        }

        const sparks::BytecodeModule* const module = script_runtime::CompileProgram(
            game.Current().Objects().Types(), allocator, compiled, Program, ExtensionScriptSchema,
            Span<const script_runtime::NamedTypeId>());
        auto* const scripts = game.engine->GetSubsystem<InteractionScriptSession>();
        if (module == nullptr || scripts == nullptr) {
            return false;
        }

        StringBuilder<256> reason(allocator);
        return scripts->Session().AddModule(*module, reason) ||
               script_runtime::FailWith("module", reason.View());
    }

    // fill(actor)이 필드를 채운 뒤에 시작한다. 실패하면 빈 값이다.
    template <class Fill>
    ObjectHandle Spawn(StringView className, Fill&& fill) noexcept {
        World& world = game.Current();
        const auto made = world.SpawnActorDeferred(Program.ClassId(className));
        if (!made || !fill(made.Value()) || !world.FinishSpawning(made.Value())) {
            return {};
        }

        return made.Value();
    }

    bool SetObject(ObjectHandle object, StringView name, ObjectHandle target) noexcept {
        FieldValue value(allocator);
        value.kind = ValueKind::WeakObjectReference;
        value.reference = target;
        World& world = game.Current();
        return script_runtime::SetFieldValue(world.Objects(), world.Access(), object,
                                             Program.IdOf(name), value);
    }

    bool SetInt(ObjectHandle object, StringView name, int64 number) noexcept {
        FieldValue value(allocator);
        value.kind = ValueKind::Int32;
        value.signedInteger = number;
        World& world = game.Current();
        return script_runtime::SetFieldValue(world.Objects(), world.Access(), object,
                                             Program.IdOf(name), value);
    }

    // target의 기능 A를 기다리는 Follower를 만들고 기다리기 시작할 때까지 돌린다.
    ObjectHandle Follow(ObjectHandle target, bool quits = false) noexcept {
        const ObjectHandle follower = Spawn("Follower", [&](ObjectHandle actor) noexcept {
            return SetObject(actor, "Follower.Target", target) &&
                   SetInt(actor, "Follower.Quits", quits ? 1 : 0);
        });
        return !follower.IsNull() && Frames(StartFrames) ? follower : ObjectHandle{};
    }

    bool Frames(uint32 count) noexcept {
        for (uint32 frame = 0; frame < count; ++frame) {
            if (!game.engine->RunFrame()) {
                return false;
            }
        }

        return true;
    }

    bool Is(ObjectHandle follower, Following state) noexcept {
        return IntIs(follower, "Follower.State", static_cast<int64>(state));
    }

    bool IntIs(ObjectHandle object, StringView name, int64 expected) noexcept {
        World& world = game.Current();
        return script_runtime::IntFieldIs(world.Objects(), world.Access(), allocator, object,
                                          Program.IdOf(name), expected);
    }

    // Checker 파생 className이 확인 checks개를 모두 하고 모두 맞았는지다.
    bool Passes(StringView className, int32 checks) noexcept {
        const ObjectHandle actor = Spawn(className, [](ObjectHandle) noexcept { return true; });
        return !actor.IsNull() && game.engine->RunFrame() && IntIs(actor, "Checker.Failed", 0) &&
               IntIs(actor, "Checker.Checks", checks);
    }

    // 이 World의 ActorExtensionSystem이다.
    ObjectHandle System() noexcept {
        return game.Current().GetSubsystem<ScriptWorldSubsystem>()->FindOrCreateSystem(
            TypeIdOf<ActorExtensionSystem>());
    }

    // 시작한 스크립트가 기다리고, 이미 끝난 기다리기의 알림까지 받는 프레임 수다.
    static constexpr uint32 StartFrames = 3;

    SystemAllocator allocator;
    script_runtime::Compiled compiled;
    InitGame game;
};

} // namespace

// 상태·기능·수신 함수마다 되는 경우와 안 되는 경우다.
TEST(ExtensionScript_FunctionsAnswer) {
    ExtensionLogs logs;
    ScriptGame script;
    REQUIRE(script.Begin());
    CHECK(script.Passes("Stateful", 22));
    CHECK(script.Passes("Ordering", 6));
    CHECK(script.Passes("Receiving", 11));
    CHECK(logs.Took(0));
}

TEST(ExtensionScript_BadArgumentsWarn) {
    ExtensionLogs logs;
    ScriptGame script;
    REQUIRE(script.Begin());
    CHECK(script.Passes("Careless", 5));
    CHECK(logs.Took(0, 5));
}

// C++가 바꾼 상태와 보낸 event를 스크립트가 받는다.
TEST(ExtensionScript_EventsReachScripts) {
    ExtensionLogs logs;
    ScriptGame script;
    REQUIRE(script.Begin());
    InitGame& game = script.game;
    const ObjectHandle hero = game.Spawn<HeroActor>();
    const ObjectHandle rock = game.Spawn<RockActor>();
    const ObjectHandle system = script.System();
    REQUIRE(!system.IsNull());
    CHECK(script.System() == system);
    const ObjectHandle watcher = script.Spawn("Watcher", [&](ObjectHandle actor) noexcept {
        return script.SetObject(actor, "Watcher.Source", system) &&
               script.SetObject(actor, "Watcher.Target", hero);
    });
    REQUIRE(!watcher.IsNull());
    REQUIRE(game.engine->RunFrame());
    // 처리기를 달 때 이미 있던 수신 Actor의 알림은 스크립트로 가지 않는다.
    CHECK(script.IntIs(watcher, "Watcher.Arrivals", 0));
    REQUIRE(game.Change(hero, game.a, InitTestOne.Id()));
    REQUIRE(game.Change(hero, game.a, InitTestTwo.Id()));
    REQUIRE(game.Change(rock, game.a, InitTestTwo.Id()));
    REQUIRE(game.Extensions().SendExtensionEvent(game.Current(), hero, InitTestFour.Id()));
    REQUIRE(game.Current().DestroyActor(game.Spawn<HeroActor>()));
    REQUIRE(game.engine->RunFrame());
    REQUIRE(game.engine->RunFrame());
    CHECK(script.IntIs(watcher, "Watcher.Twos", 1));
    CHECK(script.IntIs(watcher, "Watcher.Others", 2));
    CHECK(script.IntIs(watcher, "Watcher.Pings", 1));
    CHECK(script.IntIs(watcher, "Watcher.Arrivals", 1));
    CHECK(script.IntIs(watcher, "Watcher.Departures", 1));
    CHECK(logs.Took(0));
}

// 스크립트가 알림 안에서 상태를 바꾸면 그 변화도 듣고, 수신을 그만두게 할 수 있다.
TEST(ExtensionScript_HandlersMayChangeStates) {
    ExtensionLogs logs;
    ScriptGame script;
    REQUIRE(script.Begin());
    InitGame& game = script.game;
    const ObjectHandle hero = game.Spawn<HeroActor>();
    // 스크립트가 수신을 끝내므로 끝날 때 다시 끝내지 않는다.
    HeroActor::forgetsToRemove = true;
    const ObjectHandle system = script.System();
    const ObjectHandle reactor = script.Spawn("Reactor", [&](ObjectHandle actor) noexcept {
        return script.SetObject(actor, "Reactor.Source", system);
    });
    REQUIRE(!hero.IsNull() && !reactor.IsNull() && script.Frames(1));
    REQUIRE(game.Change(hero, game.a, InitTestOne.Id()));
    REQUIRE(script.Frames(3));
    CHECK(script.IntIs(reactor, "Reactor.Calls", 2));
    CHECK(!game.Extensions().IsReceiver(hero));
    CHECK(!game.Extensions().InitStateOf(hero, game.a).IsValid());
    CHECK(logs.Took(0));
}

// 스크립트가 다른 기능을 기다렸다가 자기 상태를 옮긴다.
TEST(ExtensionScript_WaitsForOtherFeatures) {
    ExtensionLogs logs;
    ScriptGame script;
    REQUIRE(script.Begin());
    InitGame& game = script.game;
    const ObjectHandle rock = game.Spawn<RockActor>();
    const ObjectHandle other = game.Spawn<RockActor>();
    const ObjectHandle follower = script.Follow(rock);
    REQUIRE(!follower.IsNull());
    // 앞의 상태, 다른 기능, 다른 Actor는 깨우지 않는다.
    REQUIRE(game.Change(rock, game.a, InitTestOne.Id()));
    REQUIRE(game.Change(rock, game.c, InitTestFour.Id()));
    REQUIRE(game.Change(other, game.a, InitTestFour.Id()));
    REQUIRE(script.Frames(2));
    CHECK(script.Is(follower, Following::Waiting));
    CHECK(!game.Extensions().InitStateOf(rock, game.b).IsValid());
    REQUIRE(game.Change(rock, game.a, InitTestThree.Id()));
    // 알리기 전에 되돌아가도 이른 것이다.
    REQUIRE(game.Change(rock, game.a, InitTestOne.Id()));
    REQUIRE(script.Frames(1));
    CHECK(script.Is(follower, Following::Reached));
    CHECK(game.Extensions().InitStateOf(rock, game.b) == InitTestOne.Id());
    CHECK(game.Extensions().ImplementerOf(rock, game.b) == follower);

    // 이미 이르렀으면 바로 끝난다.
    REQUIRE(game.Change(rock, game.a, InitTestFour.Id()));
    const ObjectHandle late = script.Follow(rock);
    REQUIRE(!late.IsNull());
    CHECK(script.Is(late, Following::Reached));
    CHECK(logs.Took(0));
}

// 이를 수 없게 된 기다리기는 이르지 못하고 끝난다.
TEST(ExtensionScript_WaitsEndWithoutTheState) {
    ExtensionLogs logs;
    ScriptGame script;
    REQUIRE(script.Begin());
    InitGame& game = script.game;
    const ObjectHandle rock = game.Spawn<RockActor>();
    const ObjectHandle quitter = script.Follow(rock, true);
    const ObjectHandle nobody = script.Follow({});
    REQUIRE(!quitter.IsNull() && !nobody.IsNull());
    CHECK(script.Is(quitter, Following::Ended));
    CHECK(script.Is(nobody, Following::NotStarted));

    const ObjectHandle forgotten = script.Follow(rock);
    REQUIRE(!forgotten.IsNull() && game.Extensions().RemoveActorFeatures(game.Current(), rock));
    REQUIRE(script.Frames(1));
    CHECK(script.Is(forgotten, Following::Ended));

    // RemoveReceiver 없이 사라진 Actor다. 기록은 아직 남아 있다.
    const ObjectHandle orphan = script.Follow(rock);
    REQUIRE(!orphan.IsNull());
    CHECK(script.Is(orphan, Following::Waiting));
    REQUIRE(game.Current().DestroyActor(rock) && script.Frames(2));
    CHECK(script.Is(orphan, Following::Ended));
    CHECK(logs.Took(0));
}

// 기다리는 스크립트가 있어도 World가 조용히 끝난다.
TEST(ExtensionScript_WorldsCloseWhileScriptsWait) {
    ExtensionLogs logs;
    ScriptGame script;
    REQUIRE(script.Begin());
    InitGame& game = script.game;
    const ObjectHandle follower = script.Follow(game.Spawn<RockActor>());
    REQUIRE(!follower.IsNull());
    CHECK(script.Is(follower, Following::Waiting));
    REQUIRE(game.OpenAnotherWorld() && script.Frames(2));
    CHECK(script.Is(script.Follow(game.Spawn<RockActor>()), Following::Waiting));
    CHECK(logs.Took(0));
}

// 확장을 받지 않는 World의 객체는 처음 한 번 알리고 빈 답을 준다(미리보기 World에는 스크립트가
// 없으므로 편집 World로 본다).
TEST(ExtensionScript_EditingWorldsWarnOnce) {
    ExtensionLogs logs;
    ScriptGame script;
    REQUIRE(script.Begin());
    REQUIRE(script.game.OpenAnotherWorld(WorldKind::Editor));
    CHECK(logs.Took(0));
    const ObjectHandle rock = script.game.Spawn<RockActor>();
    const ObjectHandle system = script.System();
    REQUIRE(!rock.IsNull() && !system.IsNull());
    const auto answered = script.game.Current().With<ActorExtensionSystem>(
        system, [&](const ActorExtensionSystem& extensions) noexcept {
            const WeakObjectRef<Actor> actor(rock);
            return !extensions.AddReceiver(actor) && !extensions.IsReceiver(actor) &&
                   extensions.WaitForInitState(actor, "A", {}).Handle().IsNull();
        });
    CHECK(answered && answered.Value());
    CHECK(logs.Took(0, 1));
}

// 맵을 바꾸면 앞 World의 객체는 감시를 놓고, 새 World의 객체가 이어 듣는다.
TEST(ExtensionScript_SystemsFollowTheirWorld) {
    ExtensionLogs logs;
    ScriptGame script;
    REQUIRE(script.Begin());
    InitGame& game = script.game;
    REQUIRE(!script.System().IsNull());
    CHECK(game.Describes("class watches: 1\n"));
    REQUIRE(game.OpenAnotherWorld());
    REQUIRE(game.engine->RunFrame());
    CHECK(game.Describes("class watches: 0\n"));
    CHECK(script.Passes("Stateful", 22));
    CHECK(game.Describes("class watches: 1\n"));
    CHECK(logs.Took(0));
}

} // namespace rocks::test::extension_script_tests_file
