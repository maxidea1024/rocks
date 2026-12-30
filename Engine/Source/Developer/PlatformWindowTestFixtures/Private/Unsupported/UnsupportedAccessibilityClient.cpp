#include <PlatformWindowTestFixtures/AccessibilityClient.h>

namespace rocks::platform::testing {

Result<void> RunAccessibilityClient(Allocator&, Window&, AccessibilityScript&&, Delegate<void()>&&,
                                    usize) noexcept {
    // 이 플랫폼에는 접근성 backend가 없다(Docs/Design/UiToolkit 53.4절).
    return Result<void>::Failure(ErrorCode::Unsupported);
}

Result<void> HoldClosedAccessibilityEvents(Allocator&, Delegate<void()>&&) noexcept {
    return Result<void>::Failure(ErrorCode::Unsupported);
}

} // namespace rocks::platform::testing
