#include <PlatformWindow/WindowScaleOverride.h>

namespace rocks::platform {

namespace {

float windowScaleOverride = 0.0f;

} // namespace

void SetWindowScaleOverride(float scale) noexcept {
    windowScaleOverride = scale;
}

float WindowScaleOverride() noexcept {
    return windowScaleOverride;
}

} // namespace rocks::platform
