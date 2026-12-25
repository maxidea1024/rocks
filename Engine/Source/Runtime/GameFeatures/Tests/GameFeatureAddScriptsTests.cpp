#include "GameFeatureLogCapture.h"
#include "GameFeatureScriptGame.h"

#include <Base/InitializerList.h>
#include <GameFeatures/GameFeatureActionAddScripts.generated.h>
#include <GameFeatures/GameFeatureActionAddScripts.h>
#include <GameFeatures/Script/GameFeatureScript.generated.h>
#include <GameFeatures/Script/GameFeatureSystem.generated.h>
#include <Gameplay/GameInstance.generated.h>
#include <TestSupport/Test.h>

// Sparks 객체를 두는 action의 시험이다(Docs/Design/ModularGameplay 7.4절). 프로그램은 첫 World를 연
// 뒤에 붙으므로, 항목은 읽어 둔 데이터에 기능을 등록하기 전에 적는다.
namespace rocks::test::game_feature_add_scripts_tests_file {

using game_feature_test::FeatureGame;
using game_feature_test::FeatureLog;
using game_feature_test::FeatureScriptGame;
using game_feature_test::GameFeatureLogs;
using State = GameFeatureState;

namespace {

constexpr StringView RulesSchema =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true },
{ "name": "ScriptWorldSystem", "id": @{ScriptWorldSystem}, "kind": "object" },
{ "name": "World", "id": @{ScriptWorldContext}, "kind": "object", "functions": [
  { "name": "System", "id": @{ScriptWorldContext:System}, "typeParameters": [ { "name": "T", "constraint": "ScriptWorldSystem" } ], "returns": "T", "pure": true } ] },
{ "name": "GameFeatureSystem", "id": @{GameFeatureSystem}, "kind": "object", "base": "ScriptWorldSystem", "functions": [
  { "name": "IsActive", "id": @{GameFeatureSystem:IsActive}, "parameters": [ { "name": "feature", "type": "string" } ], "returns": "bool", "pure": true } ] },
{ "name": "GameFeatureScript", "id": @{GameFeatureScript}, "kind": "object", "scriptExtensible": true, "worldAccess": true, "functions": [
  { "name": "ReceiveActivation", "id": @{GameFeatureScript:ReceiveActivation}, "overridable": true },
  { "name": "ReceiveDeactivation", "id": @{GameFeatureScript:ReceiveDeactivation}, "overridable": true } ] }
] })";

// 부른 함수를 `<이름>`으로 로그에 남긴다.
constexpr StringView RulesText = R"spark(class Rules : GameFeatureScript {
    override fn ReceiveActivation() {
        // 켜는 가운데와 이미 켜진 뒤 연 World를 가른다.
        if (World.System<GameFeatureSystem>().IsActive("Fish")) {
            Log.Warning("<rules.again>");
        } else {
            Log.Warning("<rules.on>");
        }
    }

    override fn ReceiveDeactivation() { Log.Warning("<rules.off>"); }
}

class Bait : GameFeatureScript {
    override fn ReceiveActivation() { Log.Warning("<bait.on>"); }
    override fn ReceiveDeactivation() { Log.Warning("<bait.off>"); }
}

class Broken : GameFeatureScript {
    override fn ReceiveActivation() { Assert(false, "broken activation"); }
    override fn ReceiveDeactivation() { Log.Warning("<broken.off>"); }
}

// 재정의한 것이 없어도 된다.
class Quiet : GameFeatureScript {
}

class Stranger : Actor {
}
)spark";

constexpr StringView RulesNames[] = {"Rules", "Bait", "Broken", "Quiet", "Stranger"};

constexpr script_runtime::NamedProgram RulesProgram{RulesText, RulesNames};

// 읽어 둔 기능 데이터의 action에 항목을 적는다. 기능이 Installed일 때만 뜻이 있다.
bool WriteScripts(FeatureGame& game, Span<const GameFeatureScriptEntry> entries) noexcept {
    using Action = GameFeatureActionAddScripts;
    SystemAllocator allocator;
    // 읽은 에셋은 게임 객체와 다른 Registry에 산다.
    ObjectRegistry& objects =
        game.engine->GetSubsystem<EngineAssetsSubsystem>()->Manager().Registry();
    Array<ObjectHandle> all(allocator);
    if (!objects.CollectObjects(objects.OwnerAccess(), all)) {
        return false;
    }

    uint32 written = 0;
    for (const ObjectHandle object : all) {
        auto action = objects.Resolve<Action>(objects.OwnerAccess(), object);
        if (action) {
            Array<GameFeatureScriptEntry>& scripts = action.Value().Get().Value()->scripts;
            scripts.Clear();
            written += scripts.TryAppend(entries) ? 1 : 0;
        }
    }

    return written == 1;
}

struct RulesGame : FeatureScriptGame {
    explicit RulesGame(const char* tag) noexcept
        : FeatureScriptGame(tag, RulesProgram, RulesSchema), logs("Sparks") {
    }

    bool SetScripts(Span<const GameFeatureScriptEntry> entries) noexcept {
        return WriteScripts(game, entries);
    }

    // 지난번 뒤에 스크립트가 남긴 이름을 차례로 이은 것이 expected인지다.
    bool Said(StringView expected) noexcept {
        logs.Pump();
        StringBuilder<> said(allocator);
        StringView rest = logs.text.Text();
        StringView before;
        StringView after;
        while (rest.Split("<", before, after) && after.Split(">", before, rest)) {
            CHECK(said.TryAppendFormat("{}{}", said.View().IsEmpty() ? "" : " ", before));
        }

        const bool same = said.View() == expected;
        if (!same) {
            printf("  said: %.*s\n", static_cast<int>(said.View().ByteCount()), said.View().Data());
        }

        logs.text.Clear();
        return same;
    }

    // 이 World에 살아 있는 스크립트 객체 수다.
    usize Alive() noexcept {
        return game.Current().GetSubsystem<ScriptWorldSubsystem>()->ScriptObjectCount();
    }

    GameFeatureLogs logs;
};

GameFeatureScriptEntry Entry(StringView name, bool onClient = true, bool onServer = true) noexcept {
    GameFeatureScriptEntry entry;
    entry.scriptClass = ClassRef<GameFeatureScript>(RulesProgram.ClassId(name));
    entry.onClient = onClient;
    entry.onServer = onServer;
    return entry;
}

// 검사 결과가 expected인지다. 비면 문제가 없어야 한다.
bool Says(std::initializer_list<GameFeatureScriptEntry> entries, StringView expected) noexcept {
    asset_test::AssetEnv env;
    Allocator& allocator = env.allocator;
    GameFeatureActionAddScripts action(allocator);
    for (const GameFeatureScriptEntry& entry : entries) {
        CHECK(action.scripts.TryPushBack(entry));
    }

    StringBuilder<256> problem(allocator);
    const auto valid = action.Validate(*env.target, problem);
    return problem.View() == expected &&
           (expected.IsEmpty() ? valid.IsOk()
                               : !valid && valid.Error() == ErrorCode::InvalidArgument);
}

} // namespace

// 켜면 만들고 끄면 역순으로 끝내며, 다시 켜면 새로 만든다. World를 바꾸면 그 World의 것이 끝나고
// 새 World의 것이 생긴다.
TEST(GameFeatureAddScripts_FollowsTheFeature) {
    RulesGame script("addscripts");
    FeatureGame& game = script.game;
    REQUIRE(game.Add("Fish", "", "") != nullptr && game.AddScripts("Fish", {}));
    REQUIRE(script.Begin());
    const GameFeatureScriptEntry entries[] = {Entry("Rules"), Entry("Bait")};
    REQUIRE(script.SetScripts(entries));
    REQUIRE(game.Reach("Fish", State::Loaded));
    CHECK(script.Said("") && script.Alive() == 0);
    for (uint32 round = 0; round < 2; ++round) {
        REQUIRE(game.Reach("Fish", State::Active));
        CHECK(script.Said("rules.on bait.on") && script.Alive() == 2);
        REQUIRE(game.Reach("Fish", State::Loaded));
        CHECK(script.Said("bait.off rules.off") && script.Alive() == 0);
    }

    REQUIRE(game.Reach("Fish", State::Active));
    CHECK(script.Said("rules.on bait.on"));
    REQUIRE(game.OpenNext());
    CHECK(script.Said("bait.off rules.off rules.again bait.on") && script.Alive() == 2);
    REQUIRE(game.Stop());
    CHECK(script.Said("bait.off rules.off"));
}

// 누가 World를 직접 없애도 스크립트가 끝을 보고, 남은 참조가 파괴를 막지 않는다. 그 뒤 기능을 끄고
// 켤 수 있다.
TEST(GameFeatureAddScripts_WorldDestroyedDirectly) {
    RulesGame script("addscriptgone");
    FeatureGame& game = script.game;
    REQUIRE(game.Add("Fish", "", "") != nullptr && game.AddScripts("Fish", {}));
    REQUIRE(script.Begin());
    const GameFeatureScriptEntry entries[] = {Entry("Rules"), Entry("Bait")};
    REQUIRE(script.SetScripts(entries) && game.Reach("Fish", State::Active));
    CHECK(script.Said("rules.on bait.on"));
    CHECK(game.engine->DestroyWorld(&game.Current()));
    CHECK(script.Said("bait.off rules.off"));
    const auto gone = game.WithGame([](GameInstance& instance) noexcept {
        return instance.CurrentWorld() == nullptr ? Result<void>::Success()
                                                  : Result<void>::Failure(ErrorCode::Busy);
    });
    CHECK(gone);
    REQUIRE(game.Reach("Fish", State::Loaded) && game.Reach("Fish", State::Active));
    CHECK(script.Said(""));
    REQUIRE(game.OpenNext());
    CHECK(script.Said("rules.again bait.on") && script.Alive() == 2);
}

// 함수를 재정의하지 않아도 되고, 켤 때의 스크립트 오류는 기능을 끄지 않는다.
TEST(GameFeatureAddScripts_ScriptErrorsKeepTheFeature) {
    RulesGame script("addscriptbroken");
    FeatureGame& game = script.game;
    REQUIRE(game.Add("Fish", "", "") != nullptr && game.AddScripts("Fish", {}));
    REQUIRE(script.Begin());
    const GameFeatureScriptEntry entries[] = {Entry("Broken"), Entry("Quiet"), Entry("Bait")};
    REQUIRE(script.SetScripts(entries) && game.Reach("Fish", State::Active));
    script.logs.Pump();
    CHECK(script.logs.text.Text().Contains("broken activation"));
    CHECK(script.Said("bait.on") && script.Alive() == 3);
    REQUIRE(game.Reach("Fish", State::Loaded));
    CHECK(script.Said("bait.off broken.off") && script.Alive() == 0);
}

// 어느 쪽에 두는지는 World를 열 때마다 그 모드로 정한다.
TEST(GameFeatureAddScripts_Sides) {
    RulesGame script("addscriptsides");
    FeatureGame& game = script.game;
    REQUIRE(game.Add("Fish", "", "") != nullptr && game.AddScripts("Fish", {}));
    REQUIRE(script.Begin());
    const GameFeatureScriptEntry entries[] = {Entry("Rules", false, true),
                                              Entry("Bait", true, false)};
    REQUIRE(script.SetScripts(entries) && game.Reach("Fish", State::Active));
    CHECK(script.Said("rules.on bait.on"));
    REQUIRE(game.OpenNext(NetMode::Client));
    CHECK(script.Said("bait.off rules.off bait.on"));
    REQUIRE(game.OpenNext());
    CHECK(script.Said("bait.off rules.again bait.on"));
}

// 전용 서버에는 서버 쪽만, 손님을 받는 게임에는 둘 다다.
TEST(GameFeatureAddScripts_ServerSides) {
    for (const NetMode mode : {NetMode::DedicatedServer, NetMode::ListenServer}) {
        const bool dedicated = mode == NetMode::DedicatedServer;
        RulesGame script(dedicated ? "addscriptserver" : "addscriptlisten");
        FeatureGame& game = script.game;
        game.game.netMode = mode;
        REQUIRE(game.Add("Fish", "", "") != nullptr && game.AddScripts("Fish", {}));
        REQUIRE(script.Begin());
        const GameFeatureScriptEntry entries[] = {Entry("Rules", false, true),
                                                  Entry("Bait", true, false)};
        REQUIRE(script.SetScripts(entries) && game.Reach("Fish", State::Active));
        CHECK(script.Said(dedicated ? "rules.on" : "rules.on bait.on"));
    }
}

// 만들지 못하면 앞에서 만든 것을 끝내고 켜기가 실패한다. 로그가 항목을 말한다.
TEST(GameFeatureAddScripts_FailureUndoesTheActivation) {
    RulesGame script("addscriptactor");
    FeatureGame& game = script.game;
    REQUIRE(game.Add("Fish", "", "") != nullptr && game.AddScripts("Fish", {}));
    REQUIRE(script.Begin());
    const GameFeatureScriptEntry entries[] = {Entry("Bait"), Entry("Stranger")};
    REQUIRE(script.SetScripts(entries) && game.Reach("Fish", State::Loaded));
    game.log.Clear();
    REQUIRE(game.Go("Fish", State::Active, "up") == ErrorCode::None);
    REQUIRE(game.Frame(2));
    CHECK(game.IsAt("Fish", State::Loaded) && script.Alive() == 0);
    CHECK(game.log.Took("Fish!Active:InvalidArgument up:InvalidArgument"));
    script.logs.Pump();
    CHECK(script.logs.text.Text().Contains(
        "Fish: the object of script entry 1 could not be created (InvalidArgument)"));
    CHECK(script.Said("bait.on bait.off"));
}

// 호스트가 World Subsystem을 빼면 그것을 말한다.
TEST(GameFeatureAddScripts_NeedsTheWorldSubsystem) {
    GameFeatureLogs logs;
    FeatureGame game("addscripthost");
    REQUIRE(game.Add("Fish", "", "") != nullptr && game.AddScripts("Fish", {}));
    REQUIRE(game.Start({.play = true}));
    const GameFeatureScriptEntry entry = Entry("Rules");
    REQUIRE(WriteScripts(game, Span<const GameFeatureScriptEntry>(&entry, 1)));
    REQUIRE(game.Go("Fish", State::Active, "up") == ErrorCode::None && game.Frame(4));
    CHECK(game.IsAt("Fish", State::Loaded) && game.log.Text().EndsWith("up:NotReady"));
    logs.Pump();
    CHECK(logs.text.Text().Contains("the host does not list GameFeatureScriptSubsystem"));
}

// 스크립트가 없는 게임에는 그 클래스가 없다.
TEST(GameFeatureAddScripts_NeedsTheScriptClass) {
    GameFeatureLogs logs;
    FeatureGame game("addscriptnone");
    static const WorldSubsystemType worldTypes[] = {GameFeatureScriptSubsystem::Type()};
    game.game.worldSubsystems = worldTypes;
    REQUIRE(game.Add("Fish", "", "") != nullptr && game.AddScripts("Fish", {}));
    REQUIRE(game.Start({.play = true}));
    const GameFeatureScriptEntry entry = Entry("Rules");
    REQUIRE(WriteScripts(game, Span<const GameFeatureScriptEntry>(&entry, 1)));
    REQUIRE(game.Go("Fish", State::Active, "up") == ErrorCode::None && game.Frame(4));
    CHECK(game.IsAt("Fish", State::Loaded) && game.log.Text().EndsWith("up:NotFound"));
    logs.Pump();
    CHECK(logs.text.Text().Contains(
        "Fish: the object of script entry 0 could not be created (NotFound)"));
}

// 쿠킹한 항목도 등록할 때 검사한다.
TEST(GameFeatureAddScripts_CookedEntriesAreChecked) {
    GameFeatureLogs logs;
    FeatureGame game("addscriptbase");
    GameFeatureScriptEntry entry;
    entry.scriptClass = ClassRef<GameFeatureScript>::Of<GameFeatureScript>();
    REQUIRE(game.Add("Fish", "", "") != nullptr &&
            game.AddScripts("Fish", Span<const GameFeatureScriptEntry>(&entry, 1)));
    REQUIRE(game.Start({.play = true}));
    REQUIRE(game.Go("Fish", State::Active) == ErrorCode::None && game.Frame(4));
    CHECK(game.IsAt("Fish", State::Installed));
    logs.Pump();
    CHECK(logs.text.Text().Contains(
        "script entry 0 names GameFeatureScript itself; choose a Sparks class"));
}

// 데이터 검사가 자리와 이유를 말한다.
TEST(GameFeatureAddScripts_ValidatesEntries) {
    CHECK(Says({}, ""));
    CHECK(Says({Entry("Rules"), Entry("Bait")}, ""));
    CHECK(Says({Entry("Rules"), GameFeatureScriptEntry{}}, "script entry 1 has no script class"));
    CHECK(Says({Entry("Rules", false, false)}, "script entry 0 is added on neither side"));
    CHECK(Says({Entry("Rules", true, false), Entry("Bait"), Entry("Rules", false, true)},
               "script entries 0 and 2 name the same script class"));
}

} // namespace rocks::test::game_feature_add_scripts_tests_file
