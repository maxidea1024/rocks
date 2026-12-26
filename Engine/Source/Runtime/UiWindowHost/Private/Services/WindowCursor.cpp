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
        if (confined_) {
            (void)ConfinePointer({});
        }

        if (hidden_) {
            (void)SetCursorVisible(true);
        }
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

Result<void> WindowCursor::SetCursorVisible(bool visible) noexcept {
    if (!window_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto set = window_->SetCursorVisible(visible);
    if (set) {
        hidden_ = !visible;
    }

    return set;
}

Result<void> WindowCursor::ConfinePointer(const Optional<IntRect>& area) noexcept {
    if (!window_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (!area) {
        confined_ = false;
        auto released = window_->SetMouseLocked(false);
        // 빈 사각형은 client 전체다.
        (void)window_->SetMouseLockArea(IntRect());
        return released;
    }

    if (auto placed = window_->SetMouseLockArea(area.Value()); !placed) {
        return placed;
    }

    auto locked = window_->SetMouseLocked(true);
    confined_ = static_cast<bool>(locked);
    return locked;
}

Result<void> WindowCursor::MovePointer(Vec2 at) noexcept {
    return window_ ? window_->SetCursorPosition(at.x, at.y)
                   : Result<void>::Failure(ErrorCode::NotReady);
}

bool WindowCursor::IsWindowActive() const noexcept {
    return window_ != nullptr && window_->IsActive();
}

} // namespace rocks::ui
