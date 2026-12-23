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
{ "name": "Object", "id": @{Object}, "kind": "object" },
{ "name": "Actor", "id": @{Actor}, "kind": "object", "base": "Object", "scriptExtensible": true },
{ "name": "ScriptWorldSystem", "id": @{ScriptWorldSystem}, "kind": "object" },
{ "name": "World", "id": @{ScriptWorldContext}, "kind": "object", "functions": [
  { "name": "System", "id": @{ScriptWorldContext:System}, "typeParameters": [ { "name": "T", "constraint": "ScriptWorldSystem" } ], "returns": "T", "pure": true } ] },
{ "name": "ActorExtensionSystem", "id": @{ActorExtensionSystem}, "kind": "object", "base": "ScriptWorldSystem", "events": [
  { "name": "InitStateChanged", "id": @{ActorExtensionSystem.initStateChanged}, "parameters": [ { "name": "actor", "type": "Actor?" }, { "name": "feature", "type": "string" }, { "name": "state", "type": "Tag?" } ] },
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

    on Source.InitStateChanged(actor: Actor?, feature: string, state: Tag?) {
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

// 다른 기능이 이를 때까지 기다린 뒤 자기 상태를 옮긴다.
class Follower : Actor {
    var Target: Actor? = null;
    var Waits: int32 = 0;

    async fn Follow() {
        while (!World.System<ActorExtensionSystem>().HasReached(Target, "A", Tag("Test.InitState.Three"))) {
            let extensions = World.System<ActorExtensionSystem>();
            await extensions.InitStateChanged;
            Waits = Waits + 1;
        }

        _ = World.System<ActorExtensionSystem>().ChangeInitState(Target, "B", this, Tag("Test.InitState.One"));
    }

    on Start() {
        Launch(Follow());
    }
}
)spark";

constexpr StringView ScriptNames[] = {
    "Checker",      "Checker.Checks",  "Checker.Failed", "Stateful",           "Ordering",
    "Receiving",    "Careless",        "Watcher",        "Watcher.Source",     "Watcher.Target",
    "Watcher.Twos", "Watcher.Others",  "Watcher.Pings",  "Watcher.Departures", "Watcher.Arrivals",
    "Follower",     "Follower.Target", "Follower.Waits"};

constexpr script_runtime::NamedProgram Program{ScriptText, ScriptNames};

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

// 스크립트가 다른 기능을 기다렸다가 자기 상태를 옮긴다.
TEST(ExtensionScript_WaitsForOtherFeatures) {
    ExtensionLogs logs;
    ScriptGame script;
    REQUIRE(script.Begin());
    InitGame& game = script.game;
    const ObjectHandle rock = game.Spawn<RockActor>();
    const ObjectHandle follower = script.Spawn("Follower", [&](ObjectHandle actor) noexcept {
        return script.SetObject(actor, "Follower.Target", rock);
    });
    REQUIRE(!follower.IsNull());
    REQUIRE(game.engine->RunFrame());
    REQUIRE(game.Change(rock, game.a, InitTestOne.Id()));
    REQUIRE(game.engine->RunFrame());
    CHECK(script.IntIs(follower, "Follower.Waits", 1));
    CHECK(!game.Extensions().InitStateOf(rock, game.b).IsValid());
    REQUIRE(game.Change(rock, game.a, InitTestThree.Id()));
    REQUIRE(game.engine->RunFrame());
    CHECK(script.IntIs(follower, "Follower.Waits", 2));
    CHECK(game.Extensions().InitStateOf(rock, game.b) == InitTestOne.Id());
    CHECK(game.Extensions().ImplementerOf(rock, game.b) == follower);
    CHECK(logs.Took(0));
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
