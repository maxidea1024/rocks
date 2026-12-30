#pragma once

#include <Core/Math/MathUtility.h>

namespace rocks::ui {

// 10ⁿ ≤ value < 10ⁿ⁺¹인 10ⁿ이다(로그 오차를 곱셈으로 바로잡는다). value는 양의 유한수다.
inline double PowerOfTenAtMost(double value) noexcept {
    constexpr double Ten = 10.0;
    double power = platform::PlatformMath::Pow(
        Ten, math::Floor(platform::PlatformMath::Log(value) / platform::PlatformMath::Log(Ten)));
    while (power * Ten <= value) {
        power *= Ten;
    }

    while (power > value) {
        power /= Ten;
    }

    return power;
}

} // namespace rocks::ui
