#include <PlatformWindow/MouseLockArea.h>

namespace rocks::platform {

IntRect MouseLockClip(int32 clientWidth, int32 clientHeight, const IntRect& area) noexcept {
    if (clientWidth <= 0 || clientHeight <= 0) {
        return IntRect{};
    }

    const IntRect client({0, 0}, {clientWidth, clientHeight});
    if (area.IsEmpty()) {
        return client;
    }

    const IntVec2 minimum(area.min.x > 0 ? area.min.x : 0, area.min.y > 0 ? area.min.y : 0);
    const IntVec2 maximum(area.max.x < clientWidth ? area.max.x : clientWidth,
                          area.max.y < clientHeight ? area.max.y : clientHeight);
    if (minimum.x >= maximum.x || minimum.y >= maximum.y) {
        return IntRect{};
    }

    return IntRect(minimum, maximum);
}

} // namespace rocks::platform
