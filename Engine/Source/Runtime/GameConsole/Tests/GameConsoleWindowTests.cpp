#include "GameConsoleTestBench.h"

#include <Config/Tests/ConfigTestSupport.h>
#include <Config/UserConfig.h>
#include <GameConsole/GameConsoleModule.h>
#include <GameConsole/GameConsoleSettings.generated.h>
#include <GameConsole/GameConsoleSettings.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>

// 콘솔 창의 시험이다(Docs/Design/GameConsole.ko.md 4장): Esc 세 단계, 줄 실행, 크기 조절, 글자
// 크기.
namespace rocks::game_console_window_tests_file {

using namespace game_console_test;

namespace {

using detail::GameConsoleRoot;
using detail::GameConsoleWindow;
using input::InputEvent;
using input::Key;
using ui::console_test::AmountIs;
using ui::console_test::ConsoleScene;
using ui::console_test::ConsoleTestName;

constexpr float RatioTolerance = 0.005f;

// 창 하나와 그 화면이다. 창이 화면보다 먼저 사라진다.
struct WindowBench {
    explicit WindowBench(float scale = 1.0f) noexcept : screen(scale) {
    }

    bool Show() noexcept {
        auto made = UniquePtr<GameConsoleWindow>::TryMake(
            settings.allocator, settings.allocator, screen.viewport, screen.Desc(*settings.config));
        if (!made) {
            return false;
        }

        window = Move(made.Value());
        return window->Show() && screen.Frame();
    }

    StringView Line() const noexcept {
        return window->LogView()->Input()->GetText();
    }

    ConsoleScene settings;
    ConsoleViewport screen;
    UniquePtr<GameConsoleWindow> window;
};

// 창의 아래 테두리를 잡아 화면의 높이 y까지 끈다.
bool DragBorderTo(ConsoleViewport& screen, const GameConsoleWindow& window, float y) noexcept {
    const ui::Geometry& geometry = window.Handle()->GetGeometry();
    const Vec2 from = geometry.render.Apply(geometry.size * 0.5f);
    const auto left = input::MouseButton::Left;
    return screen.Route(InputEvent::MouseMove(from.x, from.y)) &&
           screen.Route(InputEvent::MouseDown(left, from.x, from.y)) &&
           window.Handle()->IsDragging() && screen.Route(InputEvent::MouseMove(from.x, y)) &&
           screen.Route(InputEvent::MouseUp(left, from.x, y)) && !window.Handle()->IsDragging();
}

} // namespace

// Esc는 제안을 닫고, 적던 줄을 지우고, 마지막에 창을 닫는다.
TEST(GameConsoleWindow_EscapeStepsBackOneAtATime) {
    WindowBench bench;
    REQUIRE(bench.Show());
    REQUIRE(bench.screen.Type("console_test"));
    REQUIRE(bench.window->LogView()->Input()->IsShowingSuggestions());

    REQUIRE(bench.screen.Press(Key::Escape));
    CHECK(!bench.window->LogView()->Input()->IsShowingSuggestions());
    CHECK(bench.Line() == "console_test");
    REQUIRE(bench.screen.Press(Key::Escape));
    CHECK(bench.Line().IsEmpty() && bench.window->IsShown());
    REQUIRE(bench.screen.viewport.RouteInput({}, InputEvent::KeyDown(Key::Escape)));
    CHECK(!bench.window->IsShown() && !bench.screen.viewport.HasOverlayInput());
    CHECK(bench.window->Root()->GetVisibility() == ui::Visibility::Collapsed);
}

// Enter가 줄을 한 번 실행하고 비운다. 포커스는 남아 이어서 적는다.
TEST(GameConsoleWindow_RunsTheLineAndKeepsFocus) {
    WindowBench bench;
    REQUIRE(bench.Show());
    REQUIRE(bench.screen.Type(ConsoleTestName) && bench.screen.Type(" 8"));
    REQUIRE(bench.screen.Press(Key::Enter));
    CHECK(bench.Line().IsEmpty());
    CHECK(AmountIs(bench.settings, 8));
    REQUIRE(bench.screen.Type("x"));
    CHECK(bench.Line() == "x");
}

// 적던 줄은 닫았다 열어도 남고, 이어서 적어도 지워지지 않는다.
TEST(GameConsoleWindow_KeepsTheLineWhileClosed) {
    WindowBench bench;
    REQUIRE(bench.Show());
    REQUIRE(bench.screen.Type("ab"));
    bench.window->Hide();
    REQUIRE(bench.screen.Frame());
    REQUIRE(bench.window->Show() && bench.screen.Frame());
    REQUIRE(bench.screen.Type("c"));
    CHECK(bench.Line() == "abc");
}

// 창은 화면의 너비를 모두 쓰고, 뿌리는 화면을 모두 덮는다. 아래 테두리를 끌면 높이가 바뀐다.
TEST(GameConsoleWindow_DragsItsBorderWithinTheScreen) {
    WindowBench bench;
    REQUIRE(bench.Show());
    const GameConsoleRoot& root = *bench.window->Root();
    const auto height = static_cast<float>(ViewportHeight);
    CHECK(root.GetGeometry().size == Vec2(static_cast<float>(ViewportWidth), height));
    CHECK(math::Abs(root.HeightRatio() - 0.45f) < RatioTolerance);

    // 테두리의 가운데를 잡았으므로 아래 끝은 두께의 절반만큼 아래다.
    REQUIRE(DragBorderTo(bench.screen, *bench.window, height * 0.7f));
    const float half = detail::GameConsoleHandle::Thickness * 0.5f / height;
    CHECK(math::Abs(root.HeightRatio() - 0.7f - half) < RatioTolerance);
    REQUIRE(DragBorderTo(bench.screen, *bench.window, 0.0f));
    CHECK(root.HeightRatio() == GameConsoleRoot::MinimumHeightRatio);
    REQUIRE(DragBorderTo(bench.screen, *bench.window, height * 2.0f));
    CHECK(root.HeightRatio() == GameConsoleRoot::MaximumHeightRatio);
}

// 끌어서 바꾼 높이는 사용자 설정이 되고, 설정에서 바꾼 높이는 창에 통한다.
TEST(GameConsoleWindow_KeepsItsHeightInTheUserSettings) {
    using namespace rocks::test::config;
    ConfigFixture fixture(DevelopmentRules({}));
    config::ConfigContext& context = fixture.Context();
    REQUIRE(RegisterGameConsoleTypes(fixture.registration));
    REQUIRE(context.RegisterSettings<GameConsoleSettings>());
    REQUIRE(context.AddLayerText(config::ConfigLayer::Project, "test", "Game", "<test>",
                                 R"({ "GameConsole": { "heightRatio": 0.3 } })"));
    REQUIRE(context.Sync() && context.CompleteStartup());
    ConsoleViewport screen;
    GameConsoleWindow window(fixture.system, screen.viewport, screen.Desc(context));
    REQUIRE(window.Show() && screen.Frame());
    CHECK(math::Abs(window.Root()->HeightRatio() - 0.3f) < RatioTolerance);

    REQUIRE(DragBorderTo(screen, window, static_cast<float>(ViewportHeight) * 0.6f));
    const float dragged = window.Root()->HeightRatio();
    window.Update();
    REQUIRE(context.Sync());
    window.Update();
    CHECK(math::Abs(context.Get<GameConsoleSettings>().heightRatio - dragged) < RatioTolerance);
    CHECK(window.Root()->HeightRatio() == dragged);

    REQUIRE(config::SetUserValue(context, "Game.GameConsole.heightRatio", "0.5"));
    REQUIRE(context.Sync());
    window.Update();
    CHECK(math::Abs(window.Root()->HeightRatio() - 0.5f) < RatioTolerance);
}

// viewport의 배율이 1보다 작으면 창이 그만큼 키워 글자가 배율 1보다 작아지지 않는다.
TEST(GameConsoleWindow_KeepsItsTextReadableOnSmallScreens) {
    WindowBench half(0.5f);
    REQUIRE(half.Show());
    CHECK(half.window->LogView()->GetGeometry().render.m00 == 2.0f);
    REQUIRE(half.screen.viewport.Resize(ViewportWidth, ViewportHeight, 1.5f));
    half.window->Update();
    REQUIRE(half.screen.Frame());
    CHECK(half.window->LogView()->GetGeometry().render.m00 == 1.0f);
}

// 창이 화면에서 떨어지면 콘솔은 닫힌 것으로 돌아가고 게임이 입력을 받는다.
TEST(GameConsoleWindow_ClosesWhenItLeavesTheScreen) {
    WindowBench bench;
    REQUIRE(bench.Show());
    REQUIRE(bench.screen.viewport.OverlayLayer()->RemoveChild(*bench.window->Root()));
    REQUIRE(bench.screen.Frame());
    CHECK(!bench.screen.viewport.HasOverlayInput());
    bench.window->Update();
    CHECK(!bench.window->IsShown());
}

} // namespace rocks::game_console_window_tests_file
