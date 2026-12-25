#pragma once

#include <UiWorld/GameViewportHost.h>

namespace rocks {

// 창 기능을 쓰지 않는 시험용 호스트다.
class IdleViewportHost final : public GameViewportHost {
public:
    Result<void> SetCursorVisible(bool) noexcept override {
        return Result<void>::Success();
    }

    Result<void> SetMouseLocked(bool) noexcept override {
        return Result<void>::Success();
    }

    Result<void> LockPointer(float, float) noexcept override {
        return Result<void>::Success();
    }

    void UnlockPointer() noexcept override {
    }

    Result<void> FocusViewport() noexcept override {
        return Result<void>::Success();
    }

    Result<void> SetCursorPosition(float, float) noexcept override {
        return Result<void>::Success();
    }
};

} // namespace rocks
