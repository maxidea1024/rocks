#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/ScopeExit.h>
#include <PlatformWindow/Window.h>
#include <PlatformWindow/WindowScaleOverride.h>
#include <PlatformWindow/WorkAreaLimit.h>
#include <TestSupport/Test.h>

namespace rocks::platform {

namespace {

constexpr uint32 FrameWidth = 400;
constexpr uint32 FrameHeight = 300;
// 시험용 UI 영역: 위 30 px는 제목, 그 오른쪽 끝 세 칸(42 px)은 닫기·최대화·최소화, 왼쪽 30 px는
// 시스템 메뉴(앱 아이콘)다.
constexpr int32 TitleHeight = 30;
constexpr int32 ButtonWidth = 42;
constexpr int32 IconWidth = 30;

// 위 배치의 영역 지도다(앞 항목이 이긴다: 버튼·시스템 메뉴가 제목보다 앞).
input::WindowRegionMap TestRegionMap(bool popupOpen = false) noexcept {
    const int32 width = static_cast<int32>(FrameWidth);
    input::WindowRegionMap map;
    (void)map.TryAdd(
        {{{width - ButtonWidth, 0}, {width, TitleHeight}}, input::WindowRegion::CloseButton});
    (void)map.TryAdd({{{width - 2 * ButtonWidth, 0}, {width - ButtonWidth, TitleHeight}},
                      input::WindowRegion::MaximizeButton});
    (void)map.TryAdd({{{width - 3 * ButtonWidth, 0}, {width - 2 * ButtonWidth, TitleHeight}},
                      input::WindowRegion::MinimizeButton});
    (void)map.TryAdd({{{0, 0}, {IconWidth, TitleHeight}}, input::WindowRegion::SystemMenu});
    (void)map.TryAdd({{{0, 0}, {width, TitleHeight}}, input::WindowRegion::Caption});
    map.popupOpen = popupOpen;
    return map;
}

Result<UniquePtr<Window>> CreateCustom(Allocator& allocator, bool resizable) noexcept {
    return Window::Create(allocator, {.title = "CustomFrame",
                                      .width = FrameWidth,
                                      .height = FrameHeight,
                                      .resizable = resizable,
                                      .visible = false,
                                      .frame = WindowFrame::Custom});
}

} // namespace

TEST(PlatformWindow_CustomFrameHitZones) {
    // 직접 그린 테두리가 없는 플랫폼은 아래 Unsupported 시험이 맡는다.
    if (!Window::SupportsFrame(WindowFrame::Custom)) {
        return;
    }

    SystemAllocator allocator;
    auto window = CreateCustom(allocator, true);
    REQUIRE(window);
    Window& frame = *window.Value();
    CHECK(frame.Frame() == WindowFrame::Custom && frame.IsResizable());
    // OS 테두리가 없어 client가 창 크기 그대로다.
    CHECK(frame.Width() == FrameWidth && frame.Height() == FrameHeight);
    frame.PublishRegionMap(TestRegionMap());
    const int32 right = static_cast<int32>(FrameWidth) - 1;
    const int32 bottom = static_cast<int32>(FrameHeight) - 1;
    // 크기 조절 가장자리가 UI 영역보다 먼저다(96 DPI 기준 두께 5 이상).
    CHECK(frame.HitZone({0, 0}) == WindowZone::TopLeftBorder);
    CHECK(frame.HitZone({right, 0}) == WindowZone::TopRightBorder);
    CHECK(frame.HitZone({0, bottom}) == WindowZone::BottomLeftBorder);
    CHECK(frame.HitZone({right, bottom}) == WindowZone::BottomRightBorder);
    CHECK(frame.HitZone({0, 150}) == WindowZone::LeftBorder);
    CHECK(frame.HitZone({right, 150}) == WindowZone::RightBorder);
    CHECK(frame.HitZone({200, 0}) == WindowZone::TopBorder);
    CHECK(frame.HitZone({200, bottom}) == WindowZone::BottomBorder);
    // 모서리는 가장자리 안 축에서 다른 축을 두께 + 확장까지 넓혀 잡는다(UE 10 px 모서리).
    CHECK(frame.HitZone({CustomFrameResizeBorder + 2, 0}) == WindowZone::TopLeftBorder);
    CHECK(frame.HitZone({0, CustomFrameResizeBorder + 2}) == WindowZone::TopLeftBorder);
    // 안쪽은 UI 영역이다.
    const int32 y = 2 * CustomFrameResizeBorder + 5;
    CHECK(frame.HitZone({200, y}) == WindowZone::Caption);
    CHECK(frame.HitZone({2 * CustomFrameResizeBorder + 5, y}) == WindowZone::SystemMenu);
    CHECK(frame.HitZone({right - ButtonWidth - 10, y}) == WindowZone::MaximizeButton);
    CHECK(frame.HitZone({right - 2 * ButtonWidth - 10, y}) == WindowZone::MinimizeButton);
    CHECK(frame.HitZone({right - 20, y}) == WindowZone::CloseButton);
    CHECK(frame.HitZone({200, 150}) == WindowZone::Client);
    // 열린 팝업(메뉴)이 있으면 크기 조절 가장자리를 끈다(UE AnyMenusVisible — 19.2절). 지도가
    // 그 점에 답한다.
    frame.PublishRegionMap(TestRegionMap(true));
    CHECK(frame.HitZone({200, 0}) == WindowZone::Caption);
    CHECK(frame.HitZone({0, 150}) == WindowZone::Client);
    CHECK(frame.HitZone({right, 0}) == WindowZone::CloseButton);
    frame.PublishRegionMap({});
    // 빈 지도는 전부 Client이고 가장자리만 남는다.
    CHECK(frame.HitZone({200, y}) == WindowZone::Client);
    CHECK(frame.HitZone({200, 0}) == WindowZone::TopBorder);
}

// 모달이 입력을 막은 창(지도 inputBlocked)은 직접 그린 창·OS 테두리 창 모두 모든 점이 Client다
// (Docs/Design/UiToolkit 41.7절 9항 — 제목 끌기·크기 조절·창 단추가 시작되지 않는다).
TEST(PlatformWindow_BlockedRegionMapAnswersClientEverywhere) {
    // 직접 그린 테두리가 없는 플랫폼은 지도를 읽지 않는다.
    if (!Window::SupportsFrame(WindowFrame::Custom)) {
        return;
    }

    SystemAllocator allocator;
    auto custom = CreateCustom(allocator, true);
    auto system = Window::Create(
        allocator,
        {.title = "SystemFrame", .width = FrameWidth, .height = FrameHeight, .visible = false});
    REQUIRE(custom && system);
    input::WindowRegionMap blocked = TestRegionMap();
    blocked.inputBlocked = true;
    const int32 right = static_cast<int32>(FrameWidth) - 1;
    const int32 y = 2 * CustomFrameResizeBorder + 5;
    const IntVec2 points[] = {{0, 0},
                              {200, 0},
                              {0, 150},
                              {200, y},
                              {right - 20, y},
                              {right - ButtonWidth - 10, y},
                              {2 * CustomFrameResizeBorder + 5, y},
                              {200, 150}};
    for (Window* window : {custom.Value().Get(), system.Value().Get()}) {
        window->PublishRegionMap(blocked);
        for (const IntVec2& point : points) {
            CHECK(window->HitZone(point) == WindowZone::Client);
        }

        // 막힘이 풀리면 제목은 다시 끌기 영역이다.
        window->PublishRegionMap(TestRegionMap());
        CHECK(window->HitZone({200, y}) == WindowZone::Caption);
        window->PublishRegionMap({});
    }
}

TEST(PlatformWindow_CustomFrameFixedSizeHasNoEdgesOrMaximize) {
    // 직접 그린 테두리가 없는 플랫폼은 아래 Unsupported 시험이 맡는다.
    if (!Window::SupportsFrame(WindowFrame::Custom)) {
        return;
    }

    SystemAllocator allocator;
    auto window = CreateCustom(allocator, false);
    REQUIRE(window);
    Window& frame = *window.Value();
    frame.PublishRegionMap(TestRegionMap());
    // 크기 고정 창은 가장자리 판정이 없고 최대화도 하지 않는다(UE HasMaximizeBox false).
    CHECK(!frame.IsResizable());
    CHECK(frame.HitZone({0, 150}) == WindowZone::Client);
    CHECK(frame.HitZone({200, 0}) == WindowZone::Caption);
    frame.ToggleMaximize();
    CHECK(!frame.IsMaximized());
    frame.PublishRegionMap({});
}

// 저장해 둔 자리에 다시 여는 창(Docs/Design/UiToolkit 33.25절): 자리와 논리 크기가 그대로 돌아오고,
// 화면 밖 자리는 버린다.
TEST(PlatformWindow_RestoredPlacementRoundTrip) {
    SystemAllocator allocator;
    constexpr IntVec2 Origin{40, 50};
    // 어느 모니터에도 없는 자리다(이제 없는 모니터).
    constexpr IntVec2 Gone{1000000, 1000000};
    for (const WindowFrame frame : {WindowFrame::System, WindowFrame::Custom}) {
        if (!Window::SupportsFrame(frame)) {
            continue;
        }

        WindowDesc desc{.title = "Placement",
                        .width = FrameWidth,
                        .height = FrameHeight,
                        .visible = false,
                        .useDesktopPosition = true,
                        .desktopPosition = Origin,
                        .positionClientOrigin = true,
                        .requireOnScreen = true,
                        .frame = frame,
                        .centerInWorkArea = true};
        auto window = Window::Create(allocator, desc);
        if (!window) {
            // 창 backend가 없거나, macOS에서 Cocoa run loop 없이 도는 시험 실행기다.
            CHECK(window.Error() == ErrorCode::Unsupported);
            return;
        }

        auto placed = window.Value()->RestoredPlacement();
        if (!placed && placed.Error() == ErrorCode::Unsupported) {
            return;
        }

        REQUIRE(placed);
        CHECK(placed.Value().desktopPosition == Origin);
        CHECK(placed.Value().size ==
              Vec2(static_cast<float>(FrameWidth), static_cast<float>(FrameHeight)));
        CHECK(!placed.Value().maximized && !window.Value()->IsShown());

        desc.desktopPosition = Gone;
        auto moved = Window::Create(allocator, desc);
        REQUIRE(moved);
        placed = moved.Value()->RestoredPlacement();
        REQUIRE(placed);
        CHECK(placed.Value().desktopPosition.x < Gone.x);
        CHECK(placed.Value().desktopPosition.y < Gone.y);
        CHECK(moved.Value()->IsAtDesktopPoint(Gone) == false);
    }
}

TEST(PlatformWindow_CustomFrameCloseRequestAndSystemFrameZones) {
    // 직접 그린 테두리가 없는 플랫폼은 아래 Unsupported 시험이 맡는다.
    if (!Window::SupportsFrame(WindowFrame::Custom)) {
        return;
    }

    SystemAllocator allocator;
    auto custom = CreateCustom(allocator, true);
    auto system = Window::Create(
        allocator,
        {.title = "SystemFrame", .width = FrameWidth, .height = FrameHeight, .visible = false});
    REQUIRE(custom && system);
    // 최대화 전환은 창을 화면에 띄우므로 자동 시험에서 빼고 사람 확인 목록에 둔다(최대화 때 화면 밖
    // 테두리 보정 포함). 숨긴 창은 최대화 상태가 아니다.
    CHECK(!custom.Value()->IsMaximized());
    // 닫기 요청은 OS 닫기 경로(WM_CLOSE)를 탄다.
    input::InputQueue queue(allocator);
    REQUIRE(queue.TryInitialize(64));
    custom.Value()->RequestClose();
    custom.Value()->PumpEvents(queue);
    CHECK(custom.Value()->IsCloseRequested());
    // OS 테두리 창은 가장자리를 OS가 판정하므로 UI 영역만 본다(끌기 영역 또는 클라이언트).
    CHECK(system.Value()->Frame() == WindowFrame::System);
    system.Value()->PublishRegionMap(TestRegionMap());
    CHECK(system.Value()->HitZone({0, 0}) == WindowZone::Caption);
    CHECK(system.Value()->HitZone({200, 150}) == WindowZone::Client);
    system.Value()->PublishRegionMap({});
}

TEST(PlatformWindow_WorkAreaAtReturnsMonitorWorkAreaInClientSpace) {
    SystemAllocator allocator;
    auto window = Window::Create(
        allocator,
        {.title = "WorkArea", .width = FrameWidth, .height = FrameHeight, .visible = false});
    if (!window) {
        // 창 backend가 없는 플랫폼이다.
        CHECK(window.Error() == ErrorCode::Unsupported);
        return;
    }

    // 팝업 허용 영역(UW7d): 창 client 지점이 놓인 모니터의 작업 영역이다. 비어 있지 않고, 창이
    // 그 모니터 위에 있으므로 client 원점 둘레를 덮는다.
    auto area = window.Value()->WorkAreaAt({0, 0});
    REQUIRE(area);
    CHECK(!area.Value().IsEmpty());
    // 새 창은 모니터 작업 영역 안에 놓이므로 client 원점을 덮는다.
    const IntRect rect = area.Value();
    CHECK(rect.min.x <= 0 && rect.min.y <= 0 && rect.max.x > 0 && rect.max.y > 0);
    // 같은 지점을 두 번 물으면 같은 답이다(창을 움직이지 않았다).
    auto again = window.Value()->WorkAreaAt({1, 1});
    REQUIRE(again);
    CHECK(again.Value() == area.Value());
}

TEST(PlatformWindow_CentersCustomFrameInMonitorWorkArea) {
    if (!Window::SupportsFrame(WindowFrame::Custom)) {
        return;
    }

    SystemAllocator allocator;
    auto window = Window::Create(allocator, {.title = "Centered",
                                             .width = FrameWidth,
                                             .height = FrameHeight,
                                             .visible = false,
                                             .frame = WindowFrame::Custom,
                                             .centerInWorkArea = true});
    REQUIRE(window);
    const int32 width = static_cast<int32>(window.Value()->Width());
    const int32 height = static_cast<int32>(window.Value()->Height());
    auto area = window.Value()->WorkAreaAt({width / 2, height / 2});
    REQUIRE(area);
    const IntRect& work = area.Value();
    const int32 left = -work.min.x;
    const int32 top = -work.min.y;
    const int32 right = work.max.x - width;
    const int32 bottom = work.max.y - height;
    CHECK(left >= 0 && top >= 0);
    CHECK(right >= left && right - left <= 1);
    CHECK(bottom >= top && bottom - top <= 1);
}

// 작업 영역에 상한을 두면 그보다 큰 창이 그 크기로 줄고, 창이 아는 작업 영역도 그만큼이다.
TEST(PlatformWindow_WorkAreaLimitActsAsASmallScreen) {
    if (!Window::SupportsFrame(WindowFrame::Custom)) {
        return;
    }

    constexpr IntVec2 Limit{640, 400};
    SetWorkAreaLimit(Limit);
    const ScopeExit restore([]() noexcept { SetWorkAreaLimit({}); });
    SystemAllocator allocator;
    auto window = Window::Create(allocator, {.title = "Small screen",
                                             .width = 1600,
                                             .height = 900,
                                             .visible = false,
                                             .frame = WindowFrame::Custom,
                                             .centerInWorkArea = true});
    REQUIRE(window);
    CHECK(window.Value()->Width() <= 640 && window.Value()->Height() <= 400);
    auto area = window.Value()->WorkAreaAt({0, 0});
    REQUIRE(area);
    CHECK(area.Value().max.x - area.Value().min.x <= Limit.x);
    CHECK(area.Value().max.y - area.Value().min.y <= Limit.y);
}

// 배율을 정하면 창이 그 배율의 모니터에 있는 것처럼 열린다. 논리 크기는 그대로고 픽셀이 는다.
TEST(PlatformWindow_ScaleOverrideActsAsADenseMonitor) {
    if (!Window::SupportsFrame(WindowFrame::Custom)) {
        return;
    }

    SetWindowScaleOverride(1.5f);
    const ScopeExit restore([]() noexcept { SetWindowScaleOverride(0); });
    SystemAllocator allocator;
    auto window = Window::Create(allocator, {.title = "Dense monitor",
                                             .width = 400,
                                             .height = 200,
                                             .visible = false,
                                             .frame = WindowFrame::Custom});
    REQUIRE(window);
    CHECK(window.Value()->DpiScale() == 1.5f);
    CHECK(window.Value()->Width() == 600 && window.Value()->Height() == 300);
    REQUIRE(window.Value()->SetClientSize(200, 100));
    CHECK(window.Value()->Width() == 300 && window.Value()->Height() == 150);
}

TEST(PlatformWindow_CustomFrameRejectedOnUnsupportedPlatforms) {
    if (Window::SupportsFrame(WindowFrame::Custom)) {
        return;
    }

    SystemAllocator allocator;
    auto window = CreateCustom(allocator, true);
    CHECK(!window && window.Error() == ErrorCode::Unsupported);
}

} // namespace rocks::platform
