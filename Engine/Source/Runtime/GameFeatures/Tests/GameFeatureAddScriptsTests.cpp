#include "GameFeatureLogCapture.h"
#include "GameFeatureScriptGame.h"

#include <GameFeatures/GameFeatureActionAddScripts.generated.h>
#include <GameFeatures/GameFeatureActionAddScripts.h>
#include <GameFeatures/Script/GameFeatureScript.generated.h>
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
{ "name": "GameFeatureScript", "id": @{GameFeatureScript}, "kind": "object", "scriptExtensible": true }
] })";

// 부른 hook을 `<이름>`으로 로그에 남긴다.
constexpr StringView RulesText = R"spark(class Rules : GameFeatureScript {
    on Awake() { Log.Warning("<rules.awake>"); }
    on Enable() { Log.Warning("<rules.enable>"); }
    on Disable() { Log.Warning("<rules.disable>"); }
    on Destroy() { Log.Warning("<rules.destroy>"); }
}

class Bait : GameFeatureScript {
    on Enable() { Log.Warning("<bait.enable>"); }
    on Disable() { Log.Warning("<bait.disable>"); }
}

class Broken : GameFeatureScript {
    on Enable() { Assert(false, "broken enable"); }
}

// 이 객체에는 Start가 오지 않는다.
class Starting : GameFeatureScript {
    on Start() { Log.Warning("<starting.start>"); }
}

class Stranger : Actor {
}
)spark";

constexpr StringView RulesNames[] = {"Rules", "Bait", "Broken", "Starting", "Stranger"};

constexpr script_runtime::NamedProgram RulesProgram{RulesText, RulesNames};

// 읽어 둔 기능 데이터의 action에 항목을 적는다. 기능이 Installed일 때만 뜻이 있다.
bool WriteScripts(FeatureGame& game, Span<const GameFeatureScriptEntry> entries) noexcept {
    using Action = GameFeatureActionAddScripts;
    SystemAllocator allocator;
    ObjectRegistry& objects = game.engine->Objects();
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
    SystemAllocator allocator;
    GameFeatureActionAddScripts action(allocator);
    for (const GameFeatureScriptEntry& entry : entries) {
        CHECK(action.scripts.TryPushBack(entry));
    }

    StringBuilder<256> problem(allocator);
    const auto valid = action.Validate(problem);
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
        CHECK(script.Said("rules.awake rules.enable bait.enable") && script.Alive() == 2);
        REQUIRE(game.Reach("Fish", State::Loaded));
        CHECK(script.Said("bait.disable rules.disable rules.destroy") && script.Alive() == 0);
    }

    REQUIRE(game.Reach("Fish", State::Active));
    CHECK(script.Said("rules.awake rules.enable bait.enable"));
    REQUIRE(game.OpenNext());
    // 끝나는 World의 객체는 ScriptWorld가 모두 Disable한 뒤 모두 Destroy한다.
    CHECK(script.Said("bait.disable rules.disable rules.destroy rules.awake rules.enable "
                      "bait.enable"));
    CHECK(script.Alive() == 2);
    REQUIRE(game.Stop());
    CHECK(script.Said("bait.disable rules.disable rules.destroy"));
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
    CHECK(script.Said("rules.awake rules.enable bait.enable"));
    REQUIRE(game.OpenNext(NetMode::Client));
    CHECK(script.Said("bait.disable rules.disable rules.destroy bait.enable"));
    REQUIRE(game.OpenNext());
    CHECK(script.Said("bait.disable rules.awake rules.enable bait.enable"));
}

TEST(GameFeatureAddScripts_DedicatedServerSide) {
    RulesGame script("addscriptserver");
    FeatureGame& game = script.game;
    game.game.netMode = NetMode::DedicatedServer;
    REQUIRE(game.Add("Fish", "", "") != nullptr && game.AddScripts("Fish", {}));
    REQUIRE(script.Begin());
    const GameFeatureScriptEntry entries[] = {Entry("Rules", false, true),
                                              Entry("Bait", true, false)};
    REQUIRE(script.SetScripts(entries) && game.Reach("Fish", State::Active));
    CHECK(script.Said("rules.awake rules.enable") && script.Alive() == 1);
}

// 만들지 못하면 앞에서 만든 것을 끝내고 켜기가 실패한다. 로그가 항목을 말한다.
TEST(GameFeatureAddScripts_FailureUndoesTheActivation) {
    struct Case {
        const char* tag;
        StringView script;
        ErrorCode error;
    };
    for (const Case& entry : {Case{"addscriptbroken", "Broken", ErrorCode::DependencyFailed},
                              Case{"addscriptstart", "Starting", ErrorCode::Unsupported},
                              Case{"addscriptactor", "Stranger", ErrorCode::InvalidArgument}}) {
        RulesGame script(entry.tag);
        FeatureGame& game = script.game;
        REQUIRE(game.Add("Fish", "", "") != nullptr && game.AddScripts("Fish", {}));
        REQUIRE(script.Begin());
        const GameFeatureScriptEntry entries[] = {Entry("Bait"), Entry(entry.script)};
        REQUIRE(script.SetScripts(entries) && game.Reach("Fish", State::Loaded));
        game.log.Clear();
        REQUIRE(game.Go("Fish", State::Active, "up") == ErrorCode::None);
        REQUIRE(game.Frame(2));
        CHECK(game.IsAt("Fish", State::Loaded) && script.Alive() == 0);
        StringBuilder<> expected(script.allocator);
        REQUIRE(expected.TryAppendFormat("Fish!Active:{0} up:{0}", ErrorCodeName(entry.error)));
        CHECK(game.log.Took(expected.View()));
        script.logs.Pump();
        CHECK(script.logs.text.Text().Contains(
            "Fish: the object of script entry 1 could not be created"));
        CHECK(script.Said("bait.enable bait.disable"));
    }
}

// 스크립트가 없는 게임에는 그 클래스가 없다.
TEST(GameFeatureAddScripts_NeedsTheScriptClass) {
    GameFeatureLogs logs;
    FeatureGame game("addscriptnone");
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
