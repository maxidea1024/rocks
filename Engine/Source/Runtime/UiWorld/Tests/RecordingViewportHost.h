#pragma once

#include <Core/Math/Vector2.h>
#include <UiWorld/GameViewportHost.h>

namespace rocks {

// 창 기능 호출을 기록한다.
class RecordingViewportHost final : public GameViewportHost {
public:
    Result<void> SetCursorVisible(bool visible) noexcept override {
        cursorVisible = visible;
        return Result<void>::Success();
    }

    Result<void> SetMouseLocked(bool locked) noexcept override {
        mouseLocked = locked;
        return Result<void>::Success();
    }

    Result<void> LockPointer(float x, float y) noexcept override {
        pointerLocked = true;
        lockAt = Vec2(x, y);
        return Result<void>::Success();
    }

    void UnlockPointer() noexcept override {
        pointerLocked = false;
    }

    Result<void> FocusViewport() noexcept override {
        ++focusRequests;
        return Result<void>::Success();
    }

    Result<void> SetCursorPosition(float x, float y) noexcept override {
        ++cursorMoves;
        cursorAt = Vec2(x, y);
        return Result<void>::Success();
    }

    bool cursorVisible = true;
    bool mouseLocked = false;
    bool pointerLocked = false;
    Vec2 lockAt{};
    uint32 focusRequests = 0;
    uint32 cursorMoves = 0;
    Vec2 cursorAt{};
};

} // namespace rocks
