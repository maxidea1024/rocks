#include "GameConsoleTestBench.h"

#include <Config/Tests/ConfigTestSupport.h>
#include <GameConsole/GameConsole.h>
#include <GameConsole/GameConsoleModule.h>
#include <GameConsole/GameConsoleSettings.generated.h>
#include <GameConsole/GameConsoleSettings.h>

// 콘솔을 여닫는 키와 붙이기의 시험이다(Docs/Design/GameConsole.ko.md 4.1절, 5장).
namespace rocks::game_console_tests_file {

using namespace game_console_test;

namespace {

using input::InputEvent;
using input::Key;
using rocks::test::config::ConfigFixture;
using rocks::test::config::DevelopmentRules;
using ui::console_test::ConsoleScene;

constexpr uint32 GraveCharacter = '`';
constexpr uint32 LetterCharacter = 'a';

// 콘솔 설정을 등록하고 layer를 프로젝트 설정으로 읽은 문맥이다.
struct ConsoleSettingsContext {
    explicit ConsoleSettingsContext(StringView layer) noexcept
        : fixture(DevelopmentRules({})), context(fixture.Context()) {
        REQUIRE(RegisterGameConsoleTypes(fixture.registration));
        REQUIRE(context.RegisterSettings<GameConsoleSettings>());
        REQUIRE(Write(layer));
        REQUIRE(context.CompleteStartup());
    }

    bool Write(StringView layer) noexcept {
        return context.AddLayerText(config::ConfigLayer::Project, "test", "Game", "<test>", layer)
                   .IsOk() &&
               context.Sync().IsOk();
    }

    ConfigFixture fixture;
    config::ConfigContext& context;
};

bool Tap(GameConsole& console, Key key) noexcept {
    return console.HandleKey(InputEvent::KeyDown(key)) && console.HandleKey(InputEvent::KeyUp(key));
}

} // namespace

// 키를 누르면 열리고 다시 누르면 닫힌다. 누르고 있는 반복은 여닫지 않는다.
TEST(GameConsole_OpensAndClosesWithItsKey) {
    ConsoleScene settings;
    ConsoleViewport screen;
    GameConsole console(settings.allocator);
    CHECK(!console.HandleKey(InputEvent::KeyDown(Key::F9)));
    REQUIRE(console.Attach(screen.viewport, screen.Desc(*settings.config)));
    // 창은 처음 열 때 만든다.
    CHECK(screen.viewport.OverlayLayer()->ChildCount() == 0);

    CHECK(console.HandleKey(InputEvent::KeyDown(Key::F9)));
    CHECK(console.IsOpen() && screen.viewport.HasOverlayInput());
    CHECK(console.HandleKey(InputEvent::KeyDown(Key::F9, true)));
    CHECK(console.IsOpen());
    CHECK(console.HandleKey(InputEvent::KeyUp(Key::F9)));
    CHECK(!console.HandleKey(InputEvent::KeyUp(Key::F9)));

    CHECK(Tap(console, Key::F9));
    CHECK(!console.IsOpen() && !screen.viewport.HasOverlayInput());
    CHECK(!console.HandleKey(InputEvent::KeyDown(Key::A)));
}

// 창이 포커스를 잃으면 키의 놓음이 오지 않는다. 다음 누름이 다시 여닫는다.
TEST(GameConsole_ForgetsItsKeyWhenTheWindowLosesFocus) {
    ConsoleScene settings;
    ConsoleViewport screen;
    GameConsole console(settings.allocator);
    REQUIRE(console.Attach(screen.viewport, screen.Desc(*settings.config)));
    CHECK(console.HandleKey(InputEvent::KeyDown(Key::F9)));
    CHECK(!console.HandleKey(InputEvent::FocusLost()));
    CHECK(console.IsOpen());
    CHECK(console.HandleKey(InputEvent::KeyDown(Key::F9)));
    CHECK(!console.IsOpen());
}

TEST(GameConsole_ReportsWhatItNeeds) {
    ConsoleScene settings;
    ConsoleViewport screen;
    GameConsole console(settings.allocator);
    CHECK(console.Open().Error() == ErrorCode::NotReady);
    console.Close();

    GameConsoleDesc noSettings = screen.Desc(*settings.config);
    noSettings.settings = nullptr;
    CHECK(console.Attach(screen.viewport, noSettings).Error() == ErrorCode::InvalidArgument);
    GameConsoleDesc noLog = screen.Desc(*settings.config);
    noLog.log = {};
    CHECK(console.Attach(screen.viewport, noLog).Error() == ErrorCode::InvalidArgument);
    GameConsoleDesc noShaper = screen.Desc(*settings.config);
    noShaper.shaper = {};
    CHECK(console.Attach(screen.viewport, noShaper).Error() == ErrorCode::NotReady);
    GameViewportUi notMade(screen.allocator, screen.host);
    CHECK(console.Attach(notMade, screen.Desc(*settings.config)).Error() == ErrorCode::NotReady);

    REQUIRE(console.Attach(screen.viewport, screen.Desc(*settings.config)));
    CHECK(console.Attach(screen.viewport, screen.Desc(*settings.config)).Error() ==
          ErrorCode::AlreadyExists);
}

// 출시 규칙의 문맥은 타깃이 켜지 않으면 콘솔 입력을 받지 않는다. 그러면 키도 듣지 않는다.
TEST(GameConsole_StaysOutOfAReleaseBuild) {
    ConfigFixture closed({.releaseRules = true});
    ConfigFixture open({.releaseRules = true, .allowConsoleInRelease = true});
    ConsoleViewport screen;
    GameConsole console(screen.allocator);
    CHECK(console.Attach(screen.viewport, screen.Desc(closed.Context())).Error() ==
          ErrorCode::Unsupported);
    CHECK(!console.HandleKey(InputEvent::KeyDown(Key::F9)));
    CHECK(console.Attach(screen.viewport, screen.Desc(open.Context())));
}

// 다른 층이 입력을 받고 있으면 열지 못하고 숨긴 채로 남는다.
TEST(GameConsole_StaysClosedWhileAnotherLayerHasTheInput) {
    ConsoleScene settings;
    ConsoleViewport screen;
    GameConsole first(settings.allocator);
    GameConsole second(settings.allocator);
    REQUIRE(first.Attach(screen.viewport, screen.Desc(*settings.config)));
    REQUIRE(second.Attach(screen.viewport, screen.Desc(*settings.config)));
    REQUIRE(first.Open());
    CHECK(first.Open());
    CHECK(second.Open().Error() == ErrorCode::Busy);
    CHECK(!second.IsOpen() && first.IsOpen());
    first.Close();
    CHECK(second.Open());
}

// 글자를 내는 키로 열면 그 글자는 게임과 입력 줄에 가지 않는다.
TEST(GameConsole_DropsTheCharacterOfItsKey) {
    ConsoleSettingsContext settings(R"({ "GameConsole": { "keys": ["Tilde"] } })");
    ConsoleViewport screen;
    GameConsole console(settings.fixture.system);
    REQUIRE(console.Attach(screen.viewport, screen.Desc(settings.context)));
    CHECK(!console.HandleKey(InputEvent::KeyDown(Key::F9)));
    CHECK(console.HandleKey(InputEvent::KeyDown(Key::Grave)));
    CHECK(console.IsOpen());
    CHECK(console.HandleKey(InputEvent::Text(GraveCharacter)));
    CHECK(console.HandleKey(InputEvent::KeyUp(Key::Grave)));

    // 글자가 오지 않는 자판이다. 다음 글자를 잃지 않는다.
    CHECK(Tap(console, Key::Grave));
    CHECK(!console.IsOpen());
    CHECK(!console.HandleKey(InputEvent::Text(LetterCharacter)));
    CHECK(console.HandleKey(InputEvent::KeyDown(Key::Grave)));
    CHECK(!console.HandleKey(InputEvent::KeyDown(Key::A)));
    CHECK(!console.HandleKey(InputEvent::Text(LetterCharacter)));
}

// 모르는 이름은 빼고, 남은 키로 연다. 바꾼 설정은 다음 Update부터 통한다.
TEST(GameConsole_ReadsItsKeysFromTheSettings) {
    ConsoleSettingsContext settings(R"({ "GameConsole": { "keys": ["NoSuchKey", "F2", "F3"] } })");
    ConsoleViewport screen;
    GameConsole console(settings.fixture.system);
    REQUIRE(console.Attach(screen.viewport, screen.Desc(settings.context)));
    CHECK(!console.HandleKey(InputEvent::KeyDown(Key::F9)));
    CHECK(Tap(console, Key::F2) && console.IsOpen());
    CHECK(Tap(console, Key::F3) && !console.IsOpen());

    REQUIRE(settings.Write(R"({ "GameConsole": { "keys": ["NoSuchKey"] } })"));
    console.Update();
    CHECK(!console.HandleKey(InputEvent::KeyDown(Key::F2)));
    CHECK(!console.HandleKey(InputEvent::KeyDown(Key::F9)));
    CHECK(console.Open());
}

} // namespace rocks::game_console_tests_file
