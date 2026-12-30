#include "SandboxViewportHost.h"

namespace sandbox {

SandboxViewportHost::SandboxViewportHost(platform::Window& window) noexcept : window_(window) {
}

Result<void> SandboxViewportHost::SetCursorVisible(bool visible) noexcept {
    return window_.SetCursorVisible(visible);
}

Result<void> SandboxViewportHost::SetMouseLocked(bool locked) noexcept {
    return window_.SetMouseLocked(locked);
}

Result<void> SandboxViewportHost::LockPointer(float x, float y) noexcept {
    return window_.LockPointer(x, y);
}

void SandboxViewportHost::UnlockPointer() noexcept {
    window_.UnlockPointer();
}

Result<void> SandboxViewportHost::FocusViewport() noexcept {
    return Result<void>::Success();
}

Result<void> SandboxViewportHost::SetCursorPosition(float x, float y) noexcept {
    return window_.SetCursorPosition(x, y);
}

} // namespace sandbox
