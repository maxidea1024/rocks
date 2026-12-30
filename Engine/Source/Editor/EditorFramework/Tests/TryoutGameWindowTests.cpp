#include "../Private/Tryout/TryoutGameWindow.h"
#include "TryoutWindowTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Localization/Loc.h>
#include <TestSupport/Test.h>
#include <UiCore/Rendering/NullUiRenderer.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiRender/VectorImageAtlas.h>
#include <UiWindowHost/Window/UiWindow.h>
#include <UiWindowHost/Window/UiWindowSet.h>
#include <UiWindowHost/Window/UiWindowSetListener.h>

// 새 창에서 Play할 때의 창 시험이다(Docs/Design/RocksStrata 53.5c절): 자리 셈, 숨긴 채 만들고
// 크기를 맞춘 뒤 보임, 게임 화면이 그 창에 섬, 닫으면 그 바퀴 끝에 빠지고 마지막 자리를 돌려줌.
// OS 창 대신 가짜 창을 쓴다.

namespace tryout_game_window_tests_file {

using namespace rocks;
using namespace tryout_window_test;
using editor::KeepTryoutWindowInside;
using editor::PlaceNextTryoutWindow;
using editor::PlaceTryoutWindow;
using editor::TryoutGameWindow;
using editor::TryoutPlaySettings;
using editor::TryoutWindowFrame;
using editor::TryoutWindowPlacement;

namespace {

// 셸 Tryout처럼 창 집합의 갱신과 listener를 게임 창에 넘기는 시험대다.
// 직접 그린 제목 막대의 그림이다(UiCore/Styles/CoreIcons.h와 같은 경로). 엔진의 아이콘 폴더에
// 기대지 않게 작은 사각형을 넣는다.
constexpr StringView GameWindowIconPaths[] = {
    "CoreWidgets/Window/Minimize",       "CoreWidgets/Window/Maximize",
    "CoreWidgets/Window/Restore",        "CoreWidgets/Window/Close",
    "CoreWidgets/Window/ExitFullscreen", "Common/RocksLogo"};
constexpr StringView GameWindowIconSvg =
    "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"16\" height=\"16\" viewBox=\"0 0 16 16\">"
    "<rect x=\"0\" y=\"0\" width=\"16\" height=\"16\" fill=\"#FFFFFF\"/></svg>";

struct GameWindowBench final : ui::UiWindowSetListener {
    GameWindowBench() noexcept
        : renderer(allocator), icons(allocator, renderer),
          windows(allocator, renderer, {}, icons, {}), game(allocator) {
        primary.width = 640;
        primary.height = 480;
        primary.position = {100, 100};
        auto root = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
        auto native = UniquePtr<DesktopWindow>::TryMake(allocator, primary);
        REQUIRE(root && native);
        REQUIRE(windows.Add(UniquePtr<platform::Window>(Move(native.Value())), root.Value(),
                            Invariant("Primary")));
        REQUIRE(windows.AddListener(*this));
        for (const StringView path : GameWindowIconPaths) {
            REQUIRE(icons.Register(path, {reinterpret_cast<const uint8*>(GameWindowIconSvg.Data()),
                                          GameWindowIconSvg.ByteCount()}));
        }

        windows.SetFrameUpdate(Delegate<void()>::CreateLambda([this]() noexcept { game.Tick(); }));
        game.SetWindowMaker(TryoutGameWindow::WindowMaker::CreateLambda(
            [this](Allocator& from, const platform::WindowDesc& desc) noexcept
                -> Result<UniquePtr<platform::Window>> {
                using Out = Result<UniquePtr<platform::Window>>;
                if (makeError != ErrorCode::None) {
                    return Out::Failure(makeError);
                }

                window = WindowRecord{};
                window.desc = desc;
                window.position = desc.desktopPosition;
                window.dpiScale = dpiScale;
                window.scaleWhenShown = scaleWhenShown;
                window.width =
                    static_cast<uint32>(static_cast<float>(desc.width) * dpiScale) + extraWidth;
                window.height = static_cast<uint32>(static_cast<float>(desc.height) * dpiScale);
                auto made = UniquePtr<DesktopWindow>::TryMake(from, window);
                return made ? Out::Success(UniquePtr<platform::Window>(Move(made.Value())))
                            : Out::Failure(made.Error());
            }));
    }

    ~GameWindowBench() noexcept override {
        game.Detach();
        windows.RemoveListener(*this);
    }

    bool ShouldCloseWindow(ui::UiWindow& closing) noexcept override {
        return game.ShouldClose(closing);
    }

    void OnWindowRemoved(ui::UiWindow& removed) noexcept override {
        game.OnRemoved(removed);
    }

    Result<void> Open(const TryoutPlaySettings& settings) noexcept {
        return game.Open(windows, {.settings = settings, .title = Invariant("Game")});
    }

    SystemAllocator allocator;
    ui::NullUiRenderer renderer;
    ui::VectorImageAtlas icons;
    WindowRecord primary;
    WindowRecord window;
    ErrorCode makeError = ErrorCode::None;
    // OS가 청한 것보다 넓게 만든 만큼이다.
    uint32 extraWidth = 0;
    // 게임 창이 놓이는 모니터의 배율이다. 주 창은 늘 1이다.
    float dpiScale = 1.0f;
    // 창을 보일 때 바뀌는 배율이다(0이면 그대로다).
    float scaleWhenShown = 0.0f;
    ui::UiWindowSet windows;
    TryoutGameWindow game;
};

SharedPtr<ui::Element> MakeGameView(Allocator& allocator) noexcept {
    auto made = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
    CHECK(made.IsOk());
    return made ? SharedPtr<ui::Element>(made.Value()) : SharedPtr<ui::Element>();
}

} // namespace

TEST(TryoutGameWindow_PlacesTheGameView) {
    constexpr TryoutWindowFrame frame{.leading = {5, 35}, .trailing = {5, 5}};
    TryoutPlaySettings settings;
    // 자리가 (-1, -1)이면 창 전체가 작업 영역 가운데다.
    TryoutWindowPlacement place = PlaceTryoutWindow(settings, MonitorWorkArea, frame, true);
    CHECK(place.size == IntVec2(1280, 720));
    CHECK(place.position == IntVec2((1920 - 1290) / 2 + 5, (1040 - 760) / 2 + 35));

    settings.newWindowPosition = {200, 150};
    place = PlaceTryoutWindow(settings, MonitorWorkArea, frame, true);
    CHECK(place.position == IntVec2(200, 150));
    // 화면 밖의 자리는 가운데로 돌린다.
    place = PlaceTryoutWindow(settings, MonitorWorkArea, frame, false);
    CHECK(place.position == IntVec2(320, 175));
    // 늘 가운데면 적힌 자리를 보지 않는다.
    settings.centerNewWindow = true;
    CHECK(PlaceTryoutWindow(settings, MonitorWorkArea, frame, true).position == IntVec2(320, 175));

    // 0은 작업 영역의 4분의 3이고, 작업 영역보다 큰 창은 줄인다.
    settings.newWindowWidth = 0;
    settings.newWindowHeight = 5000;
    place = PlaceTryoutWindow(settings, MonitorWorkArea, frame, true);
    CHECK(place.size == IntVec2(1440, 1000));
    CHECK(place.position.y == 35);
}

// 둘째 플레이어부터다: 앞 창의 오른쪽, 자리가 없으면 다음 줄, 아래에도 없으면 맨 윗줄이다.
TEST(TryoutGameWindow_PlacesTheNextPlayerBeside) {
    constexpr TryoutWindowFrame frame{.leading = {5, 35}, .trailing = {5, 5}};
    constexpr IntVec2 size{640, 480};
    // 앞 창이 없으면 작업 영역의 왼쪽 위다.
    TryoutWindowPlacement place = PlaceNextTryoutWindow(size, {}, MonitorWorkArea, frame);
    CHECK(place.size == size && place.position == IntVec2(5, 35));

    // 창 둘레를 함께 세어 겹치지 않는다.
    place = PlaceNextTryoutWindow(size, place, MonitorWorkArea, frame);
    CHECK(place.size == size && place.position == IntVec2(655, 35));

    // 650씩 셋은 1920을 넘는다.
    place = PlaceNextTryoutWindow(size, place, MonitorWorkArea, frame);
    CHECK(place.position == IntVec2(5, 35 + 520));
    place = PlaceNextTryoutWindow(size, TryoutWindowPlacement{size, {655, 555}}, MonitorWorkArea,
                                  frame);
    CHECK(place.position == IntVec2(5, 35));

    // 작업 영역 밖에 있던 창 옆이어도 안으로 들인다.
    place = PlaceNextTryoutWindow(size, TryoutWindowPlacement{size, {-900, -200}}, MonitorWorkArea,
                                  frame);
    CHECK(place.position == IntVec2(5, 35));

    // 0은 작업 영역의 4분의 3이고, 작업 영역보다 큰 창은 줄인다.
    place = PlaceNextTryoutWindow({0, 5000}, {}, MonitorWorkArea, frame);
    CHECK(place.size == IntVec2(1440, 1000));
}

// 기억한 자리에서 크기 설정이 커졌으면 창 전체가 화면 안에 들게 옮기고 줄인다.
TEST(TryoutGameWindow_KeepsARememberedWindowInside) {
    constexpr TryoutWindowFrame frame{.leading = {5, 35}, .trailing = {5, 5}};
    const TryoutWindowPlacement fits{{640, 480}, {700, 300}};
    TryoutWindowPlacement kept = KeepTryoutWindowInside(fits, MonitorWorkArea, frame);
    CHECK(kept.size == fits.size && kept.position == fits.position);

    kept = KeepTryoutWindowInside({{900, 480}, {1300, 0}}, MonitorWorkArea, frame);
    CHECK(kept.size == IntVec2(900, 480));
    CHECK(kept.position == IntVec2(1920 - 5 - 900, 35));

    kept = KeepTryoutWindowInside({{4000, 480}, {1300, 300}}, MonitorWorkArea, frame);
    CHECK(kept.size == IntVec2(1910, 480) && kept.position == IntVec2(5, 300));
}

TEST(TryoutGameWindow_ShowsAfterFittingTheGameView) {
    GameWindowBench bench;
    bench.extraWidth = 40;
    TryoutPlaySettings settings;
    settings.newWindowWidth = 400;
    settings.newWindowHeight = 300;
    settings.newWindowPosition = {200, 150};
    REQUIRE(bench.Open(settings));
    CHECK(bench.Open(settings).Error() == ErrorCode::AlreadyExists);
    REQUIRE(bench.game.IsOpen());
    CHECK(!bench.window.desc.visible && bench.window.desc.owner == nullptr);

    const SharedPtr<ui::Element> view = MakeGameView(bench.allocator);
    bench.game.Viewports().Show(view);
    CHECK(bench.game.Viewports().IsShown());
    CHECK(ui::Application::Find(*view) == &bench.game.Window()->App());

    // 첫 바퀴에 배치하고, 다음 바퀴에 크기를 맞추고, 그린 다음에 보인다.
    REQUIRE(bench.windows.Step());
    CHECK(bench.window.shows == 0 && bench.window.resizes == 0);
    REQUIRE(bench.windows.Step());
    CHECK(bench.window.shows == 0 && bench.window.resizes == 1);
    CHECK(view->GetGeometry().size == Vec2(400, 300));
    REQUIRE(bench.windows.Step());
    CHECK(bench.window.shows == 1);
    REQUIRE(bench.windows.Step());
    CHECK(bench.window.shows == 1 && bench.window.resizes == 1);

    // 닫으면 게임 화면을 바로 떼고, 창은 그 바퀴 끝에 빠진다.
    const Optional<TryoutWindowPlacement> last = bench.game.Close();
    REQUIRE(last);
    CHECK(last->size == IntVec2(400, 300) && last->position == IntVec2(200, 150));
    CHECK(!bench.game.IsOpen() && !bench.game.Viewports().IsShown());
    CHECK(ui::Application::Find(*view) == nullptr);
    CHECK(!bench.window.destroyed && !bench.game.Close());
    REQUIRE(bench.windows.Step());
    CHECK(bench.window.destroyed && bench.game.Window() == nullptr);

    // 창은 다시 열 수 있다. 주 창 위에 두는 설정이면 주 창의 자식 창이다.
    settings.newWindowAlwaysOnTop = true;
    REQUIRE(bench.Open(settings));
    CHECK(bench.window.desc.owner == &bench.windows.Primary()->NativeWindow());
}

// 주 창과 배율이 다른 모니터다. 되풀이해 열고 닫아도 자리와 크기가 그대로여야 한다.
TEST(TryoutGameWindow_KeepsItsPlaceOnAMonitorOfAnotherScale) {
    TryoutPlaySettings settings;
    settings.newWindowWidth = 401;
    settings.newWindowHeight = 303;
    settings.newWindowPosition = {200, 150};
    for (const float scale : {1.25f, 1.5f, 0.75f}) {
        GameWindowBench bench;
        bench.dpiScale = scale;
        for (uint32 session = 0; session < 2; ++session) {
            REQUIRE(bench.Open(settings));
            for (uint32 frame = 0; frame < 4; ++frame) {
                REQUIRE(bench.windows.Step());
            }

            CHECK(bench.window.shows == 1);
            const Optional<TryoutWindowPlacement> last = bench.game.Close();
            REQUIRE(last);
            CHECK(last->size == IntVec2(401, 303) && last->position == IntVec2(200, 150));
            settings.newWindowWidth = last->size.x;
            settings.newWindowHeight = last->size.y;
            settings.newWindowPosition = last->position;
            REQUIRE(bench.windows.Step());
        }
    }
}

// 두 모니터에 걸친 창은 보인 뒤에야 다른 배율을 받는다. 그 배율로 한 번 더 맞춘다.
TEST(TryoutGameWindow_FitsAgainWhenShowingChangesTheScale) {
    GameWindowBench bench;
    bench.scaleWhenShown = 1.5f;
    TryoutPlaySettings settings;
    settings.newWindowWidth = 400;
    settings.newWindowHeight = 300;
    settings.newWindowPosition = {200, 150};
    REQUIRE(bench.Open(settings));
    for (uint32 frame = 0; frame < 6; ++frame) {
        REQUIRE(bench.windows.Step());
    }

    CHECK(bench.window.shows == 1 && bench.window.dpiScale == 1.5f);
    const Optional<TryoutWindowPlacement> last = bench.game.Close();
    REQUIRE(last);
    CHECK(last->size == IntVec2(400, 300) && last->position == IntVec2(200, 150));
}

// 첫 프레임에 끝난 세션은 맞추지 않은 크기를 남기지 않는다.
TEST(TryoutGameWindow_ForgetsThePlaceUntilTheWindowIsFitted) {
    GameWindowBench bench;
    bench.dpiScale = 1.5f;
    REQUIRE(bench.Open(TryoutPlaySettings{}));
    REQUIRE(bench.windows.Step());
    CHECK(bench.window.shows == 0);
    CHECK(!bench.game.Close());
}

// 화면 맨 위에 두면 제목 막대가 보이도록 내린다.
TEST(TryoutGameWindow_KeepsTheTitleBarOnTheScreen) {
    GameWindowBench bench;
    TryoutPlaySettings settings;
    settings.newWindowPosition = {0, 0};
    REQUIRE(bench.Open(settings));
    for (uint32 frame = 0; frame < 4; ++frame) {
        REQUIRE(bench.windows.Step());
    }

    CHECK(bench.window.shows == 1 && bench.window.position.y == 0);
    const Optional<TryoutWindowPlacement> last = bench.game.Close();
    REQUIRE(last);
    CHECK(last->position.x == 0 && last->position.y > 0);
    CHECK(last->size == bench.game.RequestedSize());
}

TEST(TryoutGameWindow_StaysHiddenAndForgetsUnusablePlaces) {
    GameWindowBench bench;
    bench.windows.SetWindowsHidden(true);
    REQUIRE(bench.Open(TryoutPlaySettings{}));
    // 배치하지 않은 창은 자리를 남기지 않는다.
    CHECK(!bench.game.Close());
    // 닫는 중인 창이 남아 있어도 다음 창을 연다.
    REQUIRE(bench.Open(TryoutPlaySettings{}));
    for (uint32 frame = 0; frame < 4; ++frame) {
        REQUIRE(bench.windows.Step());
    }

    CHECK(bench.window.shows == 0);
    bench.window.maximized = true;
    CHECK(!bench.game.Close());

    REQUIRE(bench.windows.Step());
    bench.makeError = ErrorCode::DependencyFailed;
    CHECK(bench.Open(TryoutPlaySettings{}).Error() == ErrorCode::DependencyFailed);
    CHECK(!bench.game.IsOpen() && bench.game.Viewports().Count() == 0);
}

} // namespace tryout_game_window_tests_file
