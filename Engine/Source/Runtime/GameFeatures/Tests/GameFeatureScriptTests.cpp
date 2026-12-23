#include "../../ModularGameplay/Tests/ActorExtensionTestSupport.h"
#include "GameFeatureGameScene.h"
#include "GameFeatureLogCapture.h"

#include <Base/InitializerList.h>
#include <GameFeatures/Script/GameFeatureSystem.generated.h>
#include <GameFeatures/Script/GameFeatureSystem.h>
#include <GameplayInteractions/Tests/InteractionScriptSession.h>
#include <Object/PropertyPath.h>
#include <ScriptRuntime/Tests/NamedProgramTestSupport.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <TestSupport/Test.h>
#include <World/World.h>

// Sparks가 쓰는 GameFeatureSystem의 시험이다(Docs/Design/ModularGameplay 6.9절).
namespace rocks::test::game_feature_script_tests_file {

using game_feature_test::FeatureGame;
using game_feature_test::GameFeatureLogs;
using interaction_test::InteractionScriptSession;
using State = GameFeatureState;

namespace {

// 이 객체를 쓰는 Sparks에 보이는 것이다. 생성한 schema와 같고 쓰지 않는 멤버만 뺐다.
constexpr StringView FeatureScriptSchema =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "GameFeatureState", "id": @{GameFeatureState}, "kind": "enum", "cases": [ "Installed", "Registered", "Loaded", "Active" ] },
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true },
{ "name": "ScriptWorldSystem", "id": @{ScriptWorldSystem}, "kind": "object" },
{ "name": "World", "id": @{ScriptWorldContext}, "kind": "object", "functions": [
  { "name": "System", "id": @{ScriptWorldContext:System}, "typeParameters": [ { "name": "T", "constraint": "ScriptWorldSystem" } ], "returns": "T", "pure": true } ] },
{ "name": "GameFeatureSystem", "id": @{GameFeatureSystem}, "kind": "object", "base": "ScriptWorldSystem", "events": [
  { "name": "StateChanged", "id": @{GameFeatureSystem.stateChanged}, "parameters": [ { "name": "feature", "type": "string" }, { "name": "state", "type": "GameFeatureState" } ] },
  { "name": "Failed", "id": @{GameFeatureSystem.failed}, "parameters": [ { "name": "feature", "type": "string" }, { "name": "state", "type": "GameFeatureState" } ] } ], "functions": [
  { "name": "IsActive", "id": @{GameFeatureSystem:IsActive}, "parameters": [ { "name": "feature", "type": "string" } ], "returns": "bool", "pure": true },
  { "name": "StateOf", "id": @{GameFeatureSystem:StateOf}, "parameters": [ { "name": "feature", "type": "string" } ], "returns": "GameFeatureState?", "pure": true },
  { "name": "SetTargetState", "id": @{GameFeatureSystem:SetTargetState}, "parameters": [ { "name": "feature", "type": "string" }, { "name": "state", "type": "GameFeatureState" } ], "returns": "bool" } ] }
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

class Asking : Checker {
    on Start() {
        let features = World.System<GameFeatureSystem>();
        Expect(!features.IsActive("Fish"));
        Expect(features.StateOf("Fish") == GameFeatureState.Installed);
        Expect(features.IsActive("Boat"));
        Expect(features.StateOf("Boat") == GameFeatureState.Active);
        Expect(!features.IsActive("Nothing"));
        Expect(features.StateOf("Nothing") == null);
        Expect(features.SetTargetState("Fish", GameFeatureState.Active));
        // 지금 바뀌지 않는다.
        Expect(features.StateOf("Fish") == GameFeatureState.Installed);
    }
}

// 없는 기능과 정책이 거절하는 기능이다.
class Careless : Checker {
    on Start() {
        let features = World.System<GameFeatureSystem>();
        Expect(!features.SetTargetState("Nothing", GameFeatureState.Active));
        Expect(!features.SetTargetState("Fish", GameFeatureState.Active));
    }
}

class Watcher : Actor {
    var Source: GameFeatureSystem? = null;
    // Fish가 거친 상태를 자리마다 적는다(1 Installed, 2 Registered, 3 Loaded, 4 Active).
    var Fish: int32 = 0;
    var Others: int32 = 0;
    // 가지 못한 상태를 같은 방법으로 적는다.
    var Lost: int32 = 0;
    // 알림 안에서 물은 답이 알림과 다르면 센다. 한 프레임에 한 단계만 갈 때 0이다.
    var Wrong: int32 = 0;

    fn Digit(state: GameFeatureState): int32 {
        if (state == GameFeatureState.Active) {
            return 4;
        } else if (state == GameFeatureState.Loaded) {
            return 3;
        } else if (state == GameFeatureState.Registered) {
            return 2;
        }

        return 1;
    }

    on Source.StateChanged(feature: string, state: GameFeatureState) {
        if (feature == "Fish") {
            Fish = Fish * 10 + Digit(state);
        } else {
            Others = Others * 10 + Digit(state);
        }

        if (World.System<GameFeatureSystem>().StateOf(feature) != state) {
            Wrong = Wrong + 1;
        }
    }

    on Source.Failed(feature: string, state: GameFeatureState) {
        Lost = Lost * 10 + Digit(state);
        // 알림 안에서 다시 정할 수 있다.
        _ = World.System<GameFeatureSystem>().SetTargetState(feature, GameFeatureState.Installed);
    }
}
)spark";

constexpr StringView ScriptNames[] = {
    "Checker",        "Checker.Checks", "Checker.Failed", "Asking",       "Careless",     "Watcher",
    "Watcher.Source", "Watcher.Fish",   "Watcher.Others", "Watcher.Lost", "Watcher.Wrong"};

constexpr script_runtime::NamedProgram Program{ScriptText, ScriptNames};

// 기능을 가진 게임에 프로그램을 붙인 것이다. 컴파일한 모듈은 게임보다 오래 산다.
struct FeatureScripts {
    explicit FeatureScripts(const char* tag) noexcept : compiled(allocator), game(tag) {
        static const WorldSubsystemType worldTypes[] = {ScriptWorldSubsystem::Type()};
        game.game.worldSubsystems = worldTypes;
    }

    bool Begin(GameFeaturePolicy* policy = nullptr) noexcept {
        static const EngineSubsystemType engineTypes[] = {
            MakeSubsystemType<EngineSubsystem, InteractionScriptSession>("FeatureScripts")};
        if (!game.Start({.policy = policy, .play = true, .subsystems = engineTypes})) {
            return false;
        }

        const sparks::BytecodeModule* const module = script_runtime::CompileProgram(
            game.Current().Objects().Types(), allocator, compiled, Program, FeatureScriptSchema,
            Span<const script_runtime::NamedTypeId>());
        auto* const scripts = game.engine->GetSubsystem<InteractionScriptSession>();
        if (module == nullptr || scripts == nullptr) {
            return false;
        }

        StringBuilder<256> reason(allocator);
        return scripts->Session().AddModule(*module, reason) ||
               script_runtime::FailWith("module", reason.View());
    }

    // 이 World의 GameFeatureSystem이다.
    ObjectHandle System() noexcept {
        return game.Current().GetSubsystem<ScriptWorldSubsystem>()->FindOrCreateSystem(
            TypeIdOf<GameFeatureSystem>());
    }

    // 지금 World의 기능을 듣는 Watcher를 만들고 처리기를 달 때까지 돌린다. 실패하면 빈 값이다.
    ObjectHandle Watch() noexcept {
        World& world = game.Current();
        const auto made = world.SpawnActorDeferred(Program.ClassId("Watcher"));
        FieldValue value(allocator);
        value.kind = ValueKind::WeakObjectReference;
        value.reference = System();
        if (!made || value.reference.IsNull() ||
            !script_runtime::SetFieldValue(world.Objects(), world.Access(), made.Value(),
                                           Program.IdOf("Watcher.Source"), value) ||
            !world.FinishSpawning(made.Value()) || !game.Frame()) {
            return {};
        }

        return made.Value();
    }

    bool IntIs(ObjectHandle object, StringView name, int64 expected) noexcept {
        World& world = game.Current();
        return script_runtime::IntFieldIs(world.Objects(), world.Access(), allocator, object,
                                          Program.IdOf(name), expected);
    }

    // Checker 파생 className이 확인 checks개를 모두 하고 모두 맞았는지다.
    bool Passes(StringView className, int32 checks) noexcept {
        const auto actor = game.Current().SpawnActor(Program.ClassId(className));
        return actor && game.Frame() && IntIs(actor.Value(), "Checker.Failed", 0) &&
               IntIs(actor.Value(), "Checker.Checks", checks);
    }

    SystemAllocator allocator;
    script_runtime::Compiled compiled;
    FeatureGame game;
};

// Fish만 거절한다.
class RefusingPolicy final : public GameFeaturePolicy {
public:
    bool IsAllowed(StringView feature, StringBuilderBase& reason) noexcept override {
        return feature != "Fish" || !reason.TryAppend("the season is over");
    }
};

// 기능을 쓸 수 없는 world의 답이다: 모두 비고 Warning은 한 번이다.
bool AnswersNothing(World& world, GameFeatureLogs& logs, StringView warning) noexcept {
    const ObjectHandle system = world.GetSubsystem<ScriptWorldSubsystem>()->FindOrCreateSystem(
        TypeIdOf<GameFeatureSystem>());
    const auto answered =
        world.With<GameFeatureSystem>(system, [](const GameFeatureSystem& features) noexcept {
            return !features.IsActive("Fish") && !features.StateOf("Fish").HasValue() &&
                   !features.SetTargetState("Fish", State::Active);
        });
    logs.Pump();
    const bool warned = logs.text.Count("Warning: ") == 1 && logs.text.Text().Contains(warning);
    logs.text.Clear();
    return answered && answered.Value() && warned;
}

} // namespace

// 함수마다 되는 경우와 안 되는 경우다. 정한 목표는 다음 프레임부터 간다.
TEST(GameFeatureScript_FunctionsAnswer) {
    GameFeatureLogs logs;
    FeatureScripts script("scriptask");
    REQUIRE(script.game.Add("Fish") != nullptr);
    REQUIRE(script.game.Add("Boat", "", "a", "Active") != nullptr);
    REQUIRE(script.Begin());
    CHECK(script.Passes("Asking", 8));
    CHECK(script.game.Reach("Fish", State::Active));
    logs.Pump();
    CHECK(logs.text.Count("Warning: ") == 0 && logs.text.Count("Error: ") == 0);
}

// 없는 기능은 이 객체가, 거절은 정책 검사가 한 번씩 알린다.
TEST(GameFeatureScript_RefusedRequestsWarn) {
    GameFeatureLogs logs;
    RefusingPolicy policy;
    FeatureScripts script("scriptrefuse");
    REQUIRE(script.game.Add("Fish") != nullptr);
    REQUIRE(script.Begin(&policy));
    logs.Pump();
    logs.text.Clear();
    CHECK(script.Passes("Careless", 2));
    logs.Pump();
    CHECK(logs.text.Count("Warning: ") == 2);
    CHECK(logs.text.Text().Contains(
        "Sparks 'GameFeatureSystem.SetTargetState' failed for 'Nothing': NotFound"));
    CHECK(logs.text.Text().Contains("the season is over"));
    CHECK(script.game.IsAt("Fish", State::Installed));
}

// 상태가 한 단계 바뀔 때마다 알림이 순서대로 온다. 스크립트가 받을 때 기능은 더 가 있을 수 있어
// StateOf와는 견주지 않는다.
TEST(GameFeatureScript_EventsFollowEveryStep) {
    FeatureScripts script("scriptevents");
    FeatureGame& game = script.game;
    REQUIRE(game.Add("Fish") != nullptr && game.Add("Rain") != nullptr);
    REQUIRE(script.Begin());
    // 듣기 전의 변화는 오지 않는다.
    REQUIRE(game.Reach("Fish", State::Registered));
    const ObjectHandle watcher = script.Watch();
    REQUIRE(!watcher.IsNull());
    REQUIRE(game.Reach("Fish", State::Active) && game.Reach("Rain", State::Loaded));
    REQUIRE(game.Reach("Fish", State::Installed) && game.Frame());
    CHECK(script.IntIs(watcher, "Watcher.Fish", 34321));
    CHECK(script.IntIs(watcher, "Watcher.Others", 23));
    CHECK(script.IntIs(watcher, "Watcher.Lost", 0));
}

// 가지 못한 상태도 오고, 그 안에서 다시 정한 목표로 간다.
TEST(GameFeatureScript_FailureReachesTheHandler) {
    FeatureScripts script("scriptfail");
    FeatureGame& game = script.game;
    REQUIRE(game.Add("Fish") != nullptr);
    REQUIRE(script.Begin());
    const ObjectHandle watcher = script.Watch();
    REQUIRE(!watcher.IsNull());
    game.log.failAt = "Fish.a";
    game.log.failHook = game_feature_test::FeatureLog::Hook::Activating;
    game.log.failure = ErrorCode::NotFound;
    REQUIRE(game.Go("Fish", State::Active) == ErrorCode::None && game.Frame(8));
    CHECK(script.IntIs(watcher, "Watcher.Lost", 4));
    CHECK(script.IntIs(watcher, "Watcher.Fish", 2321));
    CHECK(game.IsAt("Fish", State::Installed));
}

// 맵을 바꾸면 앞 World의 객체는 그만 듣고, 새 World의 객체가 이어 듣는다. 상태는 그대로다.
TEST(GameFeatureScript_SystemsFollowTheirWorld) {
    FeatureScripts script("scriptworlds");
    FeatureGame& game = script.game;
    REQUIRE(game.Add("Fish") != nullptr);
    REQUIRE(script.Begin());
    REQUIRE(!script.Watch().IsNull() && game.Reach("Fish", State::Active));
    REQUIRE(game.OpenNext() && game.Frame());
    CHECK(game.IsAt("Fish", State::Active));
    const ObjectHandle watcher = script.Watch();
    REQUIRE(!watcher.IsNull());
    CHECK(script.IntIs(watcher, "Watcher.Fish", 0));
    REQUIRE(game.Reach("Fish", State::Loaded) && game.Frame());
    CHECK(script.IntIs(watcher, "Watcher.Fish", 3));
    CHECK(script.IntIs(watcher, "Watcher.Wrong", 0));
    // 듣는 스크립트가 있는 채로 끝난다.
    CHECK(game.Stop());
}

// 기능이 없는 엔진과 편집 World에서는 처음 한 번 알리고 빈 답을 준다.
TEST(GameFeatureScript_WarnsOnceWithoutFeatures) {
    static const WorldSubsystemType worldTypes[] = {ScriptWorldSubsystem::Type()};
    static const EngineSubsystemType engineTypes[] = {
        MakeSubsystemType<EngineSubsystem, InteractionScriptSession>("FeatureScripts")};
    GameFeatureLogs logs;
    actor_extension::ExtensionGame game;
    game.config.subsystems = engineTypes;
    game.game.worldSubsystems = worldTypes;
    REQUIRE(game.Start());
    CHECK(AnswersNothing(
        game.Current(), logs,
        "Sparks 'GameFeatureSystem' does nothing: this engine has no game features"));
    REQUIRE(game.OpenAnotherWorld(WorldKind::Editor));
    CHECK(AnswersNothing(game.Current(), logs,
                         "Sparks 'GameFeatureSystem' does nothing: its world is not a game world"));
}

} // namespace rocks::test::game_feature_script_tests_file
