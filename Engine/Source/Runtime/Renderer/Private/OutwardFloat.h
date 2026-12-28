#pragma once

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>

// double 상자를 float로 줄이는 반올림이다. 결과는 늘 원래 상자를 감싼다. 값은 float의 가장 큰
// 값으로 자른다.
namespace rocks::render {

// 반올림이 상자를 줄이지 않게 하는 상대 여유다(float 반올림 오차 2⁻²⁴보다 크다).
inline constexpr double OutwardFloatMargin = 1.2e-7;

// 결과는 바깥쪽이다(upper면 value 이상, 아니면 이하).
inline float OutwardFloat(double value, bool upper) noexcept {
    constexpr double Limit = static_cast<double>(NumericLimits<float>::Max());
    const double margin = math::Abs(value) * OutwardFloatMargin;
    return static_cast<float>(math::Clamp(upper ? value + margin : value - margin, -Limit, Limit));
}

inline Vec3 OutwardFloat3(const Vec3d& value, bool upper) noexcept {
    return Vec3(OutwardFloat(value.x, upper), OutwardFloat(value.y, upper),
                OutwardFloat(value.z, upper));
}

} // namespace rocks::render
