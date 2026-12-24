#include <PlatformWindow/Window.h>

namespace rocks::platform {

Result<UniquePtr<DragImage>> DragImage::Create(Allocator&, const Window&, IntVec2, IntVec2,
                                               Span<const uint8>, uint8) noexcept {
    return Result<UniquePtr<DragImage>>::Failure(ErrorCode::Unsupported);
}

// 창·게임패드 backend가 아직 없는 플랫폼(macOS 등)이다. 동작하는 척하지 않고 Unsupported를
// 반환한다.

bool Window::SupportsFrame(WindowFrame) noexcept {
    return false;
}

Result<UniquePtr<Window>> Window::Create(Allocator&, const WindowDesc& desc,
                                         WindowCreateReport* report) noexcept {
    const ErrorCode error = desc.width == 0 || desc.height == 0 || !desc.title.IsValidUtf8() ||
                                    !AreWindowIconsValid(desc.icons)
                                ? ErrorCode::InvalidArgument
                                : ErrorCode::Unsupported;
    if (report != nullptr) {
        *report = WindowCreateReport{};
        report->code = error;
    }

    return Result<UniquePtr<Window>>::Failure(error);
}

Result<UniquePtr<GamepadBackend>> GamepadBackend::Create(Allocator&) noexcept {
    return Result<UniquePtr<GamepadBackend>>::Failure(ErrorCode::Unsupported);
}

// 이 플랫폼의 DPI는 창 backend가 따로 정한다(Android density — 그 플랫폼 단계).
bool EnableHighDpiAwareness() noexcept {
    return false;
}

void PumpSentMessages() noexcept {
}

// 창 backend가 없으면 펌프·대기할 것이 없다.
void PumpMessages() noexcept {
}

void WaitForMessages(uint32) noexcept {
}

bool HasPendingWindowEvents() noexcept {
    return false;
}

void WakeMessageWait() noexcept {
}

bool IsApplicationForeground() noexcept {
    return true;
}

DesktopSessionState QueryDesktopSessionState() noexcept {
    return DesktopSessionState::Unknown;
}

Result<bool> QueryDesktopSessionLocked() noexcept {
    return Result<bool>::Failure(ErrorCode::Unsupported);
}

// 메인 스레드를 나누지 않는 플랫폼이다(Docs/Design/MacPlatform.ko.md 3절).
int RunMainThreadHost(int (*body)(void*) noexcept, void* context, void (*)(int) noexcept) noexcept {
    return body(context);
}

void RunOnMainThread(void (*function)(void*) noexcept, void* context) noexcept {
    function(context);
}

} // namespace rocks::platform
