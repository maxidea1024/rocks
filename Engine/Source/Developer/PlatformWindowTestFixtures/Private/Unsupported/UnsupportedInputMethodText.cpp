#include <PlatformWindowTestFixtures/InputMethodText.h>

// Windows도 이 파일을 쓴다. 숨긴 창에 IMM·TSF 조합을 만들어 보내는 길이 없다.
namespace rocks::platform::testing {

Result<void> ComposeInputMethodText(Window&, const char16_t*) noexcept {
    return Result<void>::Failure(ErrorCode::Unsupported);
}

Result<void> CommitInputMethodText(Window&, const char16_t*) noexcept {
    return Result<void>::Failure(ErrorCode::Unsupported);
}

} // namespace rocks::platform::testing
