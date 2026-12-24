#include <PlatformWindowTestFixtures/WindowFocus.h>

#include <Platform/Win64/WindowsHeadersBegin.h>

#include <Windows.h>

#include <Platform/Win64/WindowsHeadersEnd.h>

namespace rocks::platform::testing {

Result<void> GiveWindowFocus(Window& window) noexcept {
    // SetFocus는 이 스레드의 초점만 옮긴다. 전경 창은 그대로다.
    (void)::SetFocus(static_cast<HWND>(window.NativeHandle().window));
    return window.HasFocus() ? Result<void>::Success()
                             : Result<void>::Failure(ErrorCode::DependencyFailed);
}

} // namespace rocks::platform::testing
