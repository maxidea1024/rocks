#pragma once

#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>

// 거리장 추적의 CPU 짝들이 같이 쓰는 상자 구간이다(셰이더 DistanceFieldBoxInterval과 같은 식).
namespace rocks::render::detail {

struct DistanceFieldRayInterval {
    double enter = 0.0;
    double leave = 0.0;
};

// 광선이 원점이 중심인 상자 안에 있는 구간이다. 0 이상 maxTime 이하로 자르고, 만나지 않으면 enter가
// leave보다 크다.
inline DistanceFieldRayInterval DistanceFieldBoxInterval(const Vec3d& start, const Vec3d& direction,
                                                         const Vec3d& extent,
                                                         double maxTime) noexcept {
    // 축과 나란한 광선은 아주 작은 기울기로 본다(0으로 나누지 않는다).
    const auto safe = [](double value) noexcept {
        return math::Abs(value) < 1.0e-12 ? 1.0e-12 : value;
    };
    const double starts[3] = {start.x, start.y, start.z};
    const double directions[3] = {safe(direction.x), safe(direction.y), safe(direction.z)};
    const double extents[3] = {extent.x, extent.y, extent.z};
    DistanceFieldRayInterval out;
    out.leave = maxTime;
    for (int axis = 0; axis < 3; ++axis) {
        const double first = (-extents[axis] - starts[axis]) / directions[axis];
        const double second = (extents[axis] - starts[axis]) / directions[axis];
        out.enter = math::Max(out.enter, math::Min(first, second));
        out.leave = math::Min(out.leave, math::Max(first, second));
    }

    return out;
}

} // namespace rocks::render::detail
