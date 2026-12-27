#include <PlatformWindow/Window.h>

namespace rocks::platform {

Result<void> Window::SetOsFileDropHandler(OsFileDropHandler&&) noexcept {
    return Result<void>::Failure(ErrorCode::Unsupported);
}

Result<void> Window::SetOsFileDragHandler(OsFileDragHandler&&) noexcept {
    return Result<void>::Failure(ErrorCode::Unsupported);
}

void Window::Minimize() noexcept {
}

Result<void> Window::DrawAttention(WindowAttention) noexcept {
    return Result<void>::Failure(ErrorCode::Unsupported);
}

Result<void> Window::SetInputEnabled(bool) noexcept {
    return Result<void>::Failure(ErrorCode::Unsupported);
}

Result<void> Window::SetClientSize(uint32, uint32) noexcept {
    return Result<void>::Failure(ErrorCode::Unsupported);
}

Result<void> Window::SetClientArea(const IntRect&) noexcept {
    return Result<void>::Failure(ErrorCode::Unsupported);
}

Result<void> Window::SetClientPixels(IntVec2) noexcept {
    return Result<void>::Failure(ErrorCode::Unsupported);
}

Result<void> Window::CenterOn(const Window&) noexcept {
    return Result<void>::Failure(ErrorCode::Unsupported);
}

void Window::ToggleMaximize() noexcept {
}

void Window::RequestClose() noexcept {
}

bool Window::IsMaximized() const noexcept {
    return false;
}

Result<WindowPlacement> Window::RestoredPlacement() const noexcept {
    const auto origin = ClientToDesktop({});
    if (!origin) {
        return Result<WindowPlacement>::Failure(origin.Error());
    }

    return Result<WindowPlacement>::Success(
        {.desktopPosition = origin.Value(),
         .size = Vec2(static_cast<float>(Width()), static_cast<float>(Height())) / DpiScale(),
         .maximized = IsMaximized()});
}

bool Window::IsShown() const noexcept {
    return true;
}

void Window::PumpEvents(input::InputQueue& queue) noexcept {
    PumpMessages();
    TakeEvents(queue);
}

Result<void> Window::SetWindowMode(WindowMode mode) noexcept {
    return mode == WindowMode::Windowed ? Result<void>::Success()
                                        : Result<void>::Failure(ErrorCode::Unsupported);
}

WindowMode Window::GetWindowMode() const noexcept {
    return WindowMode::Windowed;
}

Result<void> Window::SetFullscreenSize(IntVec2 size) noexcept {
    return size == IntVec2() ? Result<void>::Success()
                             : Result<void>::Failure(ErrorCode::Unsupported);
}

bool Window::SupportsFullscreenSize(IntVec2, uint32) const noexcept {
    return false;
}

uint32 Window::MonitorCount() const noexcept {
    return 1;
}

uint32 Window::MonitorIndex() const noexcept {
    return 0;
}

Result<void> Window::MoveToMonitor(uint32 index) noexcept {
    return index == 0 ? Result<void>::Success() : Result<void>::Failure(ErrorCode::InvalidArgument);
}

bool Window::IsResizable() const noexcept {
    return true;
}

bool Window::IsMinimizable() const noexcept {
    return true;
}

bool Window::IsMaximizable() const noexcept {
    return true;
}

WindowZone Window::HitZone(IntVec2) const noexcept {
    return WindowZone::Client;
}

bool Window::IsActive() const noexcept {
    return HasFocus();
}

WindowFrame Window::Frame() const noexcept {
    return WindowFrame::System;
}

float Window::DpiScale() const noexcept {
    return 1.0f;
}

bool Window::ConsumeDpiChange(float&) noexcept {
    return false;
}

void Window::ActivateTextInput(TextInputClient&) noexcept {
}

void Window::DeactivateTextInput(TextInputClient&) noexcept {
}

void Window::CancelTextComposition(TextInputClient&) noexcept {
}

void Window::NotifyTextInputLayoutChanged(TextInputClient&) noexcept {
}

void Window::ProcessTextInput(uint32) noexcept {
}

void Window::SetAccessibilityEnabled(bool) noexcept {
}

bool Window::IsAccessibilityActive() const noexcept {
    return false;
}

void Window::PublishAccessibility(UniquePtr<AccessibilitySnapshot>) noexcept {
}

Result<void> Window::TakeAccessibilityRequests(Array<AccessibilityRequest>&) noexcept {
    return Result<void>::Success();
}

void Window::AnnounceAccessibility(StringView) noexcept {
}

bool Window::ConsumeRepaint() noexcept {
    return true;
}

void Window::SetLiveResizeHandler(LiveResizeHandler&&) noexcept {
}

void Window::PublishRegionMap(const input::WindowRegionMap&) noexcept {
}

void Window::SetMouseCursor(input::MouseCursor) noexcept {
}

Result<void> Window::SetCursorImages(input::MouseCursor, Span<const WindowIconImage>,
                                     Vec2) noexcept {
    return Result<void>::Failure(ErrorCode::Unsupported);
}

Result<void> Window::SetCursorVisible(bool) noexcept {
    return Result<void>::Failure(ErrorCode::Unsupported);
}

Result<void> Window::SetMouseLocked(bool) noexcept {
    return Result<void>::Failure(ErrorCode::Unsupported);
}

Result<void> Window::SetMouseLockArea(const IntRect&) noexcept {
    return Result<void>::Failure(ErrorCode::Unsupported);
}

Result<void> Window::LockPointer(float, float) noexcept {
    return Result<void>::Failure(ErrorCode::Unsupported);
}

void Window::UnlockPointer() noexcept {
}

Result<void> Window::SetCursorPosition(float, float) noexcept {
    return Result<void>::Failure(ErrorCode::Unsupported);
}

Result<IntVec2> Window::ClientToDesktop(IntVec2) const noexcept {
    return Result<IntVec2>::Failure(ErrorCode::Unsupported);
}

Result<IntVec2> Window::DesktopToClient(IntVec2) const noexcept {
    return Result<IntVec2>::Failure(ErrorCode::Unsupported);
}

Result<IntRect> Window::WorkAreaAt(IntVec2) const noexcept {
    return Result<IntRect>::Failure(ErrorCode::Unsupported);
}

bool Window::IsAtDesktopPoint(IntVec2) const noexcept {
    return false;
}

} // namespace rocks::platform
