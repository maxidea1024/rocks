#pragma once

#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <PoseRetarget/RetargetForwardAxis.h>

// 메시의 앞과 바닥에서 본 각의 계산이다(Docs/Design/PoseRetarget 4.2절).
namespace rocks::ground_math {

// 이보다 짧은 수평 벡터는 방향이 없는 것으로 본다(cm).
inline constexpr double MinimumDirectionLength = 1.0e-4;

inline Vec3d ForwardOf(RetargetForwardAxis axis) noexcept {
    switch (axis) {
    case RetargetForwardAxis::PositiveX:
        return Vec3d::UnitX();
    case RetargetForwardAxis::NegativeX:
        return -Vec3d::UnitX();
    case RetargetForwardAxis::NegativeY:
        return -Vec3d::UnitY();
    case RetargetForwardAxis::PositiveY:
    default:
        return Vec3d::UnitY();
    }
}

// 앞이 forward일 때의 옆이다. 앞이 +Y이면 +X다.
inline Vec3d SideOf(const Vec3d& forward) noexcept {
    return Cross(forward, Vec3d::UnitZ());
}

inline Vec3d Flat(const Vec3d& vector) noexcept {
    return Vec3d(vector.x, vector.y, 0.0);
}

// 위에서 볼 때 from에서 to로 돈 각이다(라디안). 어느 하나가 수직이거나 너무 짧으면 0이다.
inline double YawBetween(const Vec3d& from, const Vec3d& to) noexcept {
    const Vec3d start = Flat(from);
    const Vec3d end = Flat(to);
    if (start.Length() <= MinimumDirectionLength || end.Length() <= MinimumDirectionLength) {
        return 0.0;
    }

    return math::Atan2(Cross(start, end).z, Dot(start, end));
}

// 위로 선 축 둘레의 회전이다.
inline Quatd YawRotation(double radians) noexcept {
    return Quatd::FromUnitAxisAngle(Vec3d::UnitZ(), radians);
}

} // namespace rocks::ground_math
