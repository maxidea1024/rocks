#pragma once

#include <Core/Math/MathUtility.h>

namespace rocks {

// 컨트롤 값의 수 하나에 거는 제한이다. 최소와 최대를 따로 켠다.
struct RigControlLimit {
    double minimum = 0.0;
    double maximum = 0.0;
    bool hasMinimum = false;
    bool hasMaximum = false;

    // 최소가 최대보다 크면 최소가 나온다.
    constexpr double Apply(double value) const noexcept {
        if (hasMaximum) {
            value = math::Min(value, maximum);
        }

        return hasMinimum ? math::Max(value, minimum) : value;
    }

    bool IsFinite() const noexcept {
        return math::IsFinite(minimum) && math::IsFinite(maximum);
    }

    friend constexpr bool operator==(const RigControlLimit&,
                                     const RigControlLimit&) noexcept = default;
};

} // namespace rocks
