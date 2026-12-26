#include <Core/Memory/SystemAllocator.h>
#include <PlatformWindow/Window.h>
#include <TestSupport/Test.h>

namespace rocks::platform {

namespace {

constexpr uint32 WindowWidth = 400;
constexpr uint32 WindowHeight = 300;

// 숨긴 창이다. OS 창이 없는 플랫폼에서는 실패한다.
Result<UniquePtr<Window>> CreateMonitorWindow(Allocator& allocator) noexcept {
    return Window::Create(allocator, {.title = "WindowMonitor",
                                      .width = WindowWidth,
                                      .height = WindowHeight,
                                      .visible = false,
                                      .frame = WindowFrame::Custom});
}

} // namespace

TEST(PlatformWindow_MovesBetweenMonitorsInEveryMode) {
    if (!Window::SupportsFrame(WindowFrame::Custom)) {
        return;
    }

    SystemAllocator allocator;
    auto made = CreateMonitorWindow(allocator);
    REQUIRE(made);
    Window& window = *made.Value();
    const uint32 count = window.MonitorCount();
    const uint32 start = window.MonitorIndex();
    CHECK(count >= 1 && start < count);
    // 없는 번호는 거절하고 창은 그대로다.
    CHECK(window.MoveToMonitor(count).Error() == ErrorCode::InvalidArgument);
    CHECK(window.MoveToMonitor(Window::CurrentMonitor).Error() == ErrorCode::InvalidArgument);
    CHECK(window.MonitorIndex() == start);
    CHECK(window.MoveToMonitor(start));
    // 연결된 모니터가 하나면 여기까지다.
    for (uint32 index = 0; index < count; ++index) {
        CHECK(window.MoveToMonitor(index) && window.MonitorIndex() == index);
    }

    REQUIRE(window.SetWindowMode(WindowMode::WindowedFullscreen));
    for (uint32 index = 0; index < count; ++index) {
        CHECK(window.MoveToMonitor(index) && window.MonitorIndex() == index);
        CHECK(window.GetWindowMode() == WindowMode::WindowedFullscreen);
    }

    // 돌아온 창은 마지막 모니터에 있다.
    REQUIRE(window.SetWindowMode(WindowMode::Windowed));
    CHECK(window.MonitorIndex() == count - 1);
}

TEST(PlatformWindow_FullscreenSizesBelongToTheMonitor) {
    if (!Window::SupportsFrame(WindowFrame::Custom)) {
        return;
    }

    SystemAllocator allocator;
    auto made = CreateMonitorWindow(allocator);
    REQUIRE(made);
    const Window& window = *made.Value();
    const IntVec2 sizes[] = {{1280, 720}, {1920, 1080}, {3840, 2160}, {123, 45}};
    for (const IntVec2 size : sizes) {
        CHECK(window.SupportsFullscreenSize(size) ==
              window.SupportsFullscreenSize(size, window.MonitorIndex()));
        CHECK(!window.SupportsFullscreenSize(size, window.MonitorCount()));
    }

    CHECK(!window.SupportsFullscreenSize({123, 45}));
}

TEST(PlatformWindow_ClientPixelsAreExact) {
    if (!Window::SupportsFrame(WindowFrame::Custom)) {
        return;
    }

    SystemAllocator allocator;
    auto made = CreateMonitorWindow(allocator);
    REQUIRE(made);
    Window& window = *made.Value();
    CHECK(window.SetClientPixels({641, 363}));
    CHECK(window.Width() == 641 && window.Height() == 363);
    CHECK(window.SetClientPixels({0, 363}).Error() == ErrorCode::InvalidArgument);
    CHECK(window.SetClientPixels({641, -1}).Error() == ErrorCode::InvalidArgument);
    CHECK(window.Width() == 641 && window.Height() == 363);
}

} // namespace rocks::platform
