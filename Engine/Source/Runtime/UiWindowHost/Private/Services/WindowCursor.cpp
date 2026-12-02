#include <UiWindowHost/Services/WindowCursor.h>

namespace rocks::ui {

WindowCursor::WindowCursor(platform::Window& window) noexcept : window_(&window) {
}

WindowCursor::~WindowCursor() noexcept {
    Detach();
}

void WindowCursor::Detach() noexcept {
    if (window_) {
        window_->UnlockPointer();
    }

    window_ = nullptr;
}

Result<void> WindowCursor::LockPointer(Vec2 at) noexcept {
    if (!window_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return window_->LockPointer(at.x, at.y);
}

void WindowCursor::UnlockPointer(Vec2 releaseAt) noexcept {
    if (!window_) {
        return;
    }

    window_->UnlockPointer();
    (void)window_->SetCursorPosition(releaseAt.x, releaseAt.y);
}

} // namespace rocks::ui
