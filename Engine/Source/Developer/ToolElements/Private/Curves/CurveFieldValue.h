#pragma once

#include <Core/Math/MathUtility.h>

namespace rocks::ui {

// 곡선 편집기의 숫자 칸이 보이는 소수 자릿수와, 그 자릿수에서 같아 보이는 차이다.
inline constexpr int32 CurveFieldDigits = 6;
inline constexpr double CurveFieldTolerance = 0.5e-6;

// 칸은 반올림한 글자를 보인다. 고치지 않고 나갔을 때 그 글자로 키를 바꾸지 않게 비교한다.
inline bool IsSameFieldValue(double entered, double current) noexcept {
    return math::Abs(entered - current) <= CurveFieldTolerance;
}

} // namespace rocks::ui
