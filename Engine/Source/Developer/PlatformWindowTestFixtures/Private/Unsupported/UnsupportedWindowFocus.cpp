#include <PlatformWindowTestFixtures/WindowFocus.h>

namespace rocks::platform::testing {

Result<void> GiveWindowFocus(Window&) noexcept {
    return Result<void>::Failure(ErrorCode::Unsupported);
}

} // namespace rocks::platform::testing
