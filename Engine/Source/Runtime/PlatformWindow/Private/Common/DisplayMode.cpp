#include "DisplayMode.h"

#include <Core/Math/MathUtility.h>

namespace rocks::platform {

bool IsSameDisplaySize(const DisplayMode& left, const DisplayMode& right) noexcept {
    return left.size == right.size && left.bitsPerPixel == right.bitsPerPixel;
}

bool IsDisplayReady(const DisplayMode& wanted, const DisplayMode& now,
                    const DisplayMode& chosen) noexcept {
    if (!IsSameDisplaySize(wanted, now)) {
        return false;
    }

    if (chosen.rate <= 1 && IsSameDisplaySize(wanted, chosen)) {
        return true;
    }

    return math::Max(wanted.rate, now.rate) - math::Min(wanted.rate, now.rate) <= 1;
}

} // namespace rocks::platform
