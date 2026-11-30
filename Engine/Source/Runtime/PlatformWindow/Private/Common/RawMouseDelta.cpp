#include "RawMouseDelta.h"

namespace rocks::platform {

void RawMouseDelta::Reset() noexcept {
    hasLast_ = false;
    lastX_ = 0;
    lastY_ = 0;
}

bool RawMouseDelta::Feed(bool absolute, float x, float y, float& dx, float& dy) noexcept {
    if (!absolute) {
        dx = x;
        dy = y;
        return x != 0 || y != 0;
    }

    // 절대 표본은 직전 절대 표본과의 차이다. 첫 표본은 기준만 정한다.
    if (!hasLast_) {
        hasLast_ = true;
        lastX_ = x;
        lastY_ = y;
        return false;
    }

    dx = x - lastX_;
    dy = y - lastY_;
    lastX_ = x;
    lastY_ = y;
    return dx != 0 || dy != 0;
}

float RawMouseDelta::ToScreen(int32 normalized, int32 origin, int32 extent) noexcept {
    return static_cast<float>(origin) + static_cast<float>(normalized) /
                                            static_cast<float>(AbsoluteRange) *
                                            static_cast<float>(extent);
}

} // namespace rocks::platform
