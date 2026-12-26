#include "../Private/Tryout/TryoutGameWindow.h"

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
using editor::PlaceTryoutWindow;
using editor::TryoutGameWindow;
using editor::TryoutPlaySettings;
using editor::TryoutWindowFrame;
using editor::TryoutWindowPlacement;

namespace {

constexpr IntRect MonitorWorkArea{{0, 0}, {1920, 1040}};

// 가짜 창이 부수어진 뒤에도 시험이 보는 기록이다.
struct WindowRecord {
    platform::WindowDesc desc{};
    IntVec2 position{};
    uint32 width = 0;
    uint32 height = 0;
    uint32 shows = 0;
    uint32 resizes = 0;
    float dpiScale = 1.0f;
    // 보일 때 바뀌는 배율이다(0이면 그대로다).
    float scaleWhenShown = 0.0f;
    bool closeRequested = false;
    bool maximized = false;
    bool destroyed = false;
};

// 모니터 하나에 놓인 창이다. 크기를 바꾸면 다음 ConsumeResize가 알린다.
class DesktopWindow final : public platform::Window {
public:
    explicit DesktopWindow(WindowRecord& record) noexcept : record_(record) {
    }

    ~DesktopWindow() noexcept override {
        record_.destroyed = true;
    }

    void TakeEvents(input::InputQueue&) noexcept override {
    }

    bool IsCloseRequested() const noexcept override {
        return record_.closeRequested;
    }

    void ClearCloseRequest() noexcept override {
        record_.closeRequested = false;
    }

    uint32 Width() const noexcept override {
        return record_.width;
    }

    uint32 Height() const noexcept override {
        return record_.height;
    }

    bool ConsumeResize(uint32& width, uint32& height) noexcept override {
        width = record_.width;
        height = record_.height;
        const bool changed = resized_;
        resized_ = false;
        return changed;
    }

    bool HasFocus() const noexcept override {
        return true;
    }

    bool IsMinimized() const noexcept override {
        return false;
    }

    bool IsMaximized() const noexcept override {
        return record_.maximized;
    }

    platform::WindowFrame Frame() const noexcept override {
        return record_.desc.frame;
    }

    platform::NativeWindowHandle NativeHandle() const noexcept override {
        return {};
    }

    Result<void> SetTitle(StringView) noexcept override {
        return Result<void>::Success();
    }

    float DpiScale() const noexcept override {
        return record_.dpiScale;
    }

    Result<void> SetClientArea(const IntRect& area) noexcept override {
        record_.position = area.min;
        record_.width = static_cast<uint32>(area.max.x - area.min.x);
        record_.height = static_cast<uint32>(area.max.y - area.min.y);
        ++record_.resizes;
        resized_ = true;
        return Result<void>::Success();
    }

    void ShowAndActivate() noexcept override {
        ++record_.shows;
        if (record_.scaleWhenShown > 0.0f) {
            // OS가 제안하는 크기는 창 전체를 배율만큼 늘린 것이다.
            const float factor = record_.scaleWhenShown / record_.dpiScale;
            record_.width = static_cast<uint32>(static_cast<float>(record_.width) * factor);
            record_.height = static_cast<uint32>(static_cast<float>(record_.height) * factor);
            record_.dpiScale = record_.scaleWhenShown;
            resized_ = true;
        }
    }

    Result<IntVec2> ClientToDesktop(IntVec2 point) const noexcept override {
        return Result<IntVec2>::Success(
            IntVec2{point.x + record_.position.x, point.y + record_.position.y});
    }

    Result<IntVec2> DesktopToClient(IntVec2 point) const noexcept override {
        return Result<IntVec2>::Success(
            IntVec2{point.x - record_.position.x, point.y - record_.position.y});
    }

    Result<IntRect> WorkAreaAt(IntVec2) const noexcept override {
        return Result<IntRect>::Success(IntRect{{MonitorWorkArea.min.x - record_.position.x,
                                                 MonitorWorkArea.min.y - record_.position.y},
                                                {MonitorWorkArea.max.x - record_.position.x,
                                                 MonitorWorkArea.max.y - record_.position.y}});
    }

    Result<void> SetOsFileDropHandler(OsFileDropHandler&&) noexcept override {
        return Result<void>::Success();
    }

    Result<void> SetOsFileDragHandler(OsFileDragHandler&&) noexcept override {
        return Result<void>::Success();
    }

private:
    WindowRecord& record_;
    bool resized_ = false;
};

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
