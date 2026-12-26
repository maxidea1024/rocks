#include "../Private/DebuggerCommands.h"
#include "../Private/DebuggerGameSubsystem.h"
#include "DebuggerGameTestSupport.h"

#include <Config/Tests/ConfigTestSupport.h>

#include <Base/Compiler.h>
#include <Config/CVar.h>
#include <Config/ConfigContext.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>
#include <Gameplay/GameInstanceSubsystemCatalog.h>
#include <GameplayDebugger/GameplayDebuggerCategoryOffer.h>
#include <GameplayDebugger/GameplayDebuggerModule.h>
#include <GameplayDebugger/GameplayDebuggerSettings.generated.h>
#include <GameplayDebugger/GameplayDebuggerSettings.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleLoader.h>
#include <World/WorldSubsystemCatalog.h>

// 디버거의 콘솔 명령과 설정의 시험이다(Docs/Design/GameplayDebugger 3.6절, 3.7절).
namespace rocks::test::gameplay_debugger_console_tests_file {

namespace {

using gameplay_debugger_test::DebuggerGame;
using input::Key;
using rocks::test::config::ConfigFixture;
using rocks::test::config::DevelopmentRules;
using rocks::test::config::JoinedEquals;
using rocks::test::config::ScratchTree;

class EmptyCategory final : public GameplayDebuggerCategory {
public:
    void Collect(const GameplayDebuggerContext&, GameplayDebuggerReport& out) noexcept override {
        out.Line().Text("empty");
    }
};

constexpr GameplayDebuggerKey AlphaKeys[] = {
    {.key = Key::R, .shift = true, .control = true, .help = "Refresh"}};

// 다른 모듈의 항목이 쓰지 않는 자리다.
constexpr int32 AlphaSlot = 40;
constexpr int32 BetaSlot = 52;

// Alpha는 처음부터 켜져 있고 Beta는 꺼져 있다.
Span<const GameplayDebuggerCategoryType> TestCategories() noexcept {
    static const GameplayDebuggerCategoryType types[] = {
        [] {
            auto type = MakeGameplayDebuggerCategoryType<EmptyCategory>("Alpha");
            type.slot = AlphaSlot;
            type.needsTarget = false;
            type.keys = AlphaKeys;
            return type;
        }(),
        [] {
            auto type = MakeGameplayDebuggerCategoryType<EmptyCategory>("Beta");
            type.slot = BetaSlot;
            type.needsTarget = false;
            type.enabledByDefault = false;
            return type;
        }()};
    return Span<const GameplayDebuggerCategoryType>(types);
}

// 콘솔에 쓴 글을 모은다.
struct Transcript final : config::ConsoleSink {
    explicit Transcript(Allocator& allocator) noexcept : text(allocator) {
    }

    Result<void> Write(StringView value) noexcept override {
        return text.TryAppend(value);
    }

    String text;
};

// 디버거의 설정과 명령을 등록한 설정 문맥이다.
struct DebuggerSettingsContext {
    explicit DebuggerSettingsContext(const config::ConfigContextOptions& options = {},
                                     StringView layer = {}) noexcept
        : fixture(DevelopmentRules(options)), context(fixture.Context()) {
        auto made = SharedPtr<Transcript>::TryMake(fixture.system, fixture.system);
        const bool isReady =
            made && RegisterWorldTypes(fixture.registration).IsOk() &&
            RegisterGameplayDebuggerTypes(fixture.registration).IsOk() &&
            context.RegisterSettings<GameplayDebuggerSettings>().IsOk() &&
            detail::RegisterDebuggerCommands(context).IsOk() &&
            (layer.IsEmpty() ||
             context.AddLayerText(config::ConfigLayer::Project, "test", "Engine", "<test>", layer)
                 .IsOk()) &&
            context.Sync().IsOk() && context.CompleteStartup().IsOk() &&
            cvar::CheatsEnabled.Set(true).IsOk() && context.Sync().IsOk();
        if (!isReady) {
            platform::Fatal("Test settings could not be made");
        }

        transcript = Move(made.Value());
    }

    // line을 돌린 글이다. 다음 부름까지 유효하다.
    StringView Run(StringView line) noexcept {
        transcript->text.Clear();
        if (!context.ExecuteConsoleLine(line, transcript) || !context.Sync()) {
            platform::Fatal("Test console line could not be run");
        }

        return transcript->text.View();
    }

    // 돌린 글이 format의 {}마다 args를 넣은 것과 같은지다. 다르면 글을 출력한다.
    template <class... Args>
    bool Says(StringView line, StringView format, const Args&... args) noexcept {
        StringBuilder<> expected(fixture.system);
        expected.AppendFormat(format, args...);
        const StringView text = Run(line);
        const bool same = text == expected.View();
        if (!same) {
            printf("  the text is\n%.*s", static_cast<int>(text.ByteCount()), text.Data());
        }

        return same;
    }

    const GameplayDebuggerSettings& Settings() noexcept {
        return context.Get<GameplayDebuggerSettings>();
    }

    ConfigFixture fixture;
    config::ConfigContext& context;
    SharedPtr<Transcript> transcript;
};

// 모듈이 잇는 게임이다. 항목은 시작한 뒤 모듈의 목록에 올린다.
struct ModuleGame : DebuggerGame {
    explicit ModuleGame(DebuggerSettingsContext& settings) noexcept {
        game.subsystems = Span<const GameInstanceSubsystemType>(&connector, 1);
        config.settings = &settings.context;
        Start(false);
        if (!offer.Offer(ProcessModules().Services(), "Tests", TestCategories())) {
            platform::Fatal("Test categories could not be offered");
        }
    }

    ~ModuleGame() {
        // 항목의 목록은 게임보다 먼저 거둘 수 있다. 디버거는 만든 객체를 가지고 있다.
        offer.Withdraw();
    }

    const GameInstanceSubsystemType connector = detail::DebuggerGameSubsystem::Type();
    GameplayDebuggerCategoryOffer offer;
};

// 디버거를 이은 게임이다. 설정을 읽는다.
struct SettingsGame : DebuggerGame {
    explicit SettingsGame(DebuggerSettingsContext& settings) noexcept {
        config.settings = &settings.context;
        Add(TestCategories());
        Start();
    }
};

} // namespace

// 모듈이 Subsystem 둘을 엔진의 목록에 올린다.
TEST(GameplayDebuggerConsole_IsOfferedByTheModule) {
    DebuggerSettingsContext settings;
    ModuleGame scene(settings);
    HostServices& services = ProcessModules().Services();
    const auto* const worlds = services.Find<WorldSubsystemCatalog>();
    const auto* const games = services.Find<GameInstanceSubsystemCatalog>();
    REQUIRE(worlds != nullptr && games != nullptr);
    CHECK(worlds->OwnerOf(GameplayDebuggerSubsystem::Type().key) == "GameplayDebugger");
    CHECK(games->OwnerOf(scene.connector.key) == "GameplayDebugger");
}

TEST(GameplayDebuggerConsole_RunsTheCommands) {
    // 치트 명령은 출시 규칙에 없다.
    if constexpr (IsReleaseBuild) {
        return;
    }

    DebuggerSettingsContext settings;
    CHECK(settings.Says("game.debugger.toggle", "no game is running\n"));
    {
        ModuleGame scene(settings);
        CHECK(settings.Says("game.debugger.toggle", "the gameplay debugger is on\n"));
        CHECK(scene.Debugger().IsActive(0));
        CHECK(settings.Says("game.debugger.toggle", "the gameplay debugger is off\n"));
        CHECK(!scene.Debugger().IsActive(0));

        CHECK(settings.Says("game.debugger.select", "there is no pawn in view\n"));
        CHECK(!scene.Debugger().IsActive(0));
        const ObjectHandle pawn = scene.SpawnInView(500.0);
        CHECK(settings.Says("game.debugger.select",
                            "the gameplay debugger shows DebuggerTestPawn#{}\n", pawn.slot));
        CHECK(scene.Debugger().IsActive(0) && scene.Debugger().Target(0) == pawn);
        CHECK(settings.Says("game.debugger.select_player",
                            "the gameplay debugger shows DebuggerTestPawn#{}\n", scene.own.slot));
        CHECK(scene.Debugger().Target(0) == scene.own);

        StringBuilder<> line(scene.allocator);
        line.AppendFormat("game.debugger.select #{}", pawn.slot);
        CHECK(settings.Says(line.View(), "the gameplay debugger shows DebuggerTestPawn#{}\n",
                            pawn.slot));
        CHECK(settings.Says("game.debugger.select Nobody", "there is no Actor \"Nobody\"\n"));
        CHECK(settings.Says("game.debugger.select Hero#x",
                            "\"Hero#x\" is not the name of an Actor; write Hero#12, #12 or "
                            "Hero\n"));
        CHECK(settings.Run("game.debugger.select DebuggerTestPawn")
                  .StartsWith("more than one Actor matches \"DebuggerTestPawn\", so choose one "
                              "of these:\n  DebuggerTestPawn#"));
        CHECK(scene.Debugger().Target(0) == pawn);
    }

    CHECK(settings.Says("game.debugger.toggle", "no game is running\n"));
}

TEST(GameplayDebuggerConsole_SwitchesCategories) {
    if constexpr (IsReleaseBuild) {
        return;
    }

    DebuggerSettingsContext settings;
    ModuleGame scene(settings);
    CHECK(settings.Run("game.debugger.list")
              .Contains("  row 4, key 0: Alpha (on)\n      [Ctrl+Shift+R] Refresh\n"));
    CHECK(settings.Run("game.debugger.list").Contains("  row 5, key 2: Beta (off)\n"));
    CHECK(settings.Says("game.debugger.category beta", "Beta is on\n"));
    CHECK(settings.Says("game.debugger.category beta", "Beta is off\n"));
    CHECK(settings.Says("game.debugger.category Beta on", "Beta is on\n"));
    CHECK(settings.Says("game.debugger.category Beta ON", "Beta is on\n"));
    CHECK(settings.Says("game.debugger.category Beta maybe",
                        "\"maybe\" is not a state; write on or off\n"));
    CHECK(settings.Says("game.debugger.category Gamma",
                        "there is no category \"Gamma\" (game.debugger.list prints them)\n"));
    CHECK(settings.Run("game.debugger.list").Contains("  row 5, key 2: Beta (on)\n"));
}

// 카메라와 게임 UI의 명령은 디버거가 켜져 있을 때만 바꾼다.
TEST(GameplayDebuggerConsole_SwitchesTheScreenTools) {
    if constexpr (IsReleaseBuild) {
        return;
    }

    DebuggerSettingsContext settings;
    ModuleGame scene(settings);
    CHECK(settings.Says("game.debugger.camera", "the gameplay debugger is off\n"));
    CHECK(settings.Says("game.debugger.ui off", "the gameplay debugger is off\n"));
    CHECK(!scene.Debugger().IsCameraEnabled(0) && !scene.Debugger().IsGameUiHidden(0));
    REQUIRE(scene.Debugger().SetActive(0, true));
    CHECK(settings.Says("game.debugger.camera", "the free camera is on\n"));
    CHECK(settings.Says("game.debugger.camera on", "the free camera is on\n"));
    CHECK(scene.Debugger().IsCameraEnabled(0));
    CHECK(settings.Says("game.debugger.camera", "the free camera is off\n"));
    CHECK(
        settings.Says("game.debugger.camera maybe", "\"maybe\" is not a state; write on or off\n"));
    CHECK(!scene.Debugger().IsCameraEnabled(0));
    CHECK(settings.Says("game.debugger.ui", "the game UI is off\n"));
    CHECK(scene.Debugger().IsGameUiHidden(0));
    CHECK(settings.Says("game.debugger.ui on", "the game UI is on\n"));
    CHECK(!scene.Debugger().IsGameUiHidden(0));
}

// 디버거가 있는 게임이 필요하다. 출시 빌드에는 디버거가 없다.
#if ROCKS_DEBUG_DRAWING
// 맵을 옮기면 새 World의 디버거를 다시 잇는다. 켠 항목은 남고, 디버거는 꺼져 있다.
TEST(GameplayDebuggerSettings_SurviveTravel) {
    DebuggerSettingsContext settings;
    ModuleGame scene(settings);
    REQUIRE(scene.Debugger().SetActive(0, true));
    // 옮기기 바로 전에 바꾼 것도 남는다.
    REQUIRE(scene.Debugger().SetCategoryEnabled(0, "Beta", true));
    REQUIRE(scene.Debugger().SetCategoryEnabled(0, "Alpha", false));
    MapDesc next;
    next.name = "Mill";
    REQUIRE(scene.Instance(
        [&](GameInstance& instance) noexcept { return instance.OpenWorld(next).IsOk(); }));
    scene.Frames(1);
    CHECK(!scene.Debugger().IsActive(0));
    Array<GameplayDebuggerCategoryState> states(scene.allocator);
    REQUIRE(scene.Debugger().Categories(0, states));
    // 다른 모듈의 항목도 있다.
    usize found = 0;
    for (const GameplayDebuggerCategoryState& state : states) {
        if (state.name == "Alpha" || state.name == "Beta") {
            ++found;
            CHECK(state.isEnabled == (state.name == "Beta"));
        }
    }

    CHECK(found == 2);
    scene.Tap(Key::Apostrophe);
    CHECK(scene.Debugger().IsActive(0));
    CHECK(settings.Says("game.debugger.toggle", "the gameplay debugger is off\n"));
}

// 설정의 키와 고르는 거리다.
TEST(GameplayDebuggerSettings_ChangeTheKeysAndTheDistance) {
    DebuggerSettingsContext settings({}, R"({ "GameplayDebugger": {
        "activationKey": "F9", "maxSelectDistance": 400, "holdMilliseconds": 50 } })");
    SettingsGame scene(settings);
    scene.Tap(Key::Apostrophe);
    CHECK(!scene.Debugger().IsActive(0));
    (void)scene.SpawnInView(500.0);
    scene.Press(Key::F9);
    scene.Frames(4);
    CHECK(scene.Debugger().IsActive(0));
    CHECK(scene.Debugger().Target(0).IsNull());
    CHECK(scene.Shows("Tap [F9] to close or hold to select a new pawn (hold [Shift+F9] to select "
                      "the local player). Use [Num0]-[Num9] to toggle categories and [Num-], "
                      "[Num+] to change the row.\n"));
}

// 바꾼 항목만 사용자 설정에 남고, 다음 게임이 읽는다. 기본으로 되돌리면 지운다. 적재되지 않은
// 모듈의 항목은 그대로 둔다.
TEST(GameplayDebuggerSettings_RememberTheCategories) {
    DebuggerSettingsContext settings({}, R"({ "GameplayDebugger": {
        "enabledCategories": ["Elsewhere"] } })");
    {
        SettingsGame scene(settings);
        REQUIRE(scene.Debugger().SetCategoryEnabled(0, "beta", true));
        REQUIRE(scene.Debugger().SetCategoryEnabled(0, "alpha", false));
        scene.Frames(3);
        CHECK(JoinedEquals(settings.Settings().enabledCategories, "Elsewhere,Beta"));
        CHECK(JoinedEquals(settings.Settings().disabledCategories, "Alpha"));
    }

    SettingsGame scene(settings);
    Array<GameplayDebuggerCategoryState> states(scene.allocator);
    REQUIRE(scene.Debugger().Categories(0, states));
    REQUIRE(states.Size() == 2);
    CHECK(!states[0].isEnabled && states[1].isEnabled);
    REQUIRE(scene.Debugger().SetCategoryEnabled(0, "Alpha", true));
    REQUIRE(scene.Debugger().SetCategoryEnabled(0, "Beta", false));
    // World가 끝날 때 남은 것을 적는다.
    scene.Stop();
    CHECK(JoinedEquals(settings.Settings().enabledCategories, "Elsewhere"));
    CHECK(settings.Settings().disabledCategories.IsEmpty());
}

// 사용자 폴더가 있으면 파일에 쓴다.
TEST(GameplayDebuggerSettings_SaveTheUserFile) {
    ScratchTree tree;
    REQUIRE(tree.Make());
    SystemAllocator system;
    const String engine = tree.Path(system, "Engine");
    const String project = tree.Path(system, "Game");
    const String user = tree.Path(system, "User");
    config::ConfigContextOptions options;
    options.mode = config::ConfigMode::Standard;
    options.engineDir = engine.View();
    options.projectDir = project.View();
    options.projectName = "Game";
    options.userDataDir = user.View();
    DebuggerSettingsContext settings(options);
    SettingsGame scene(settings);
    REQUIRE(scene.Debugger().SetCategoryEnabled(0, "Beta", true));
    scene.Frames(3);
    bool exists = false;
    const String text = tree.Read(system, "User/Game/Config/Engine.json", &exists);
    CHECK(exists && text.View().Contains("Beta"));
}

#endif // ROCKS_DEBUG_DRAWING

} // namespace rocks::test::gameplay_debugger_console_tests_file
