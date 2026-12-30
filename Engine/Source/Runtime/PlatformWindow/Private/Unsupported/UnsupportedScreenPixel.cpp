#include <PlatformWindow/ScreenPixel.h>

namespace rocks::platform {

bool CanReadScreenPixels() noexcept {
    return false;
}

Result<ScreenPixel> ReadScreenPixelUnderCursor() noexcept {
    return Result<ScreenPixel>::Failure(ErrorCode::Unsupported);
}

} // namespace rocks::platform
