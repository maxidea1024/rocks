#include "TwoBoneMath.h"

#include <Core/Math/MathUtility.h>
#include <IkRig/IkMath.h>

namespace rocks::ik_detail {

namespace {

using ik_math::SafeNormal;

} // namespace

Vec3d TwoBoneDirection(const Vec3d& root, const Vec3d& joint, const Vec3d& end,
                       const Vec3d& goal) noexcept {
    Vec3d direction = SafeNormal(goal - root);
    if (direction == Vec3d::Zero()) {
        direction = SafeNormal(end - root);
    }

    if (direction == Vec3d::Zero()) {
        direction = SafeNormal(joint - root);
    }

    return direction;
}

void PlaceTwoBones(const Vec3d& root, const Vec3d& direction, const Vec3d& bend, double upperLength,
                   double lowerLength, double distance, Vec3d& joint, Vec3d& end) noexcept {
    if (distance >= upperLength + lowerLength) {
        joint = root + direction * upperLength;
        end = joint + direction * lowerLength;
        return;
    }

    // 두 뼈로 만들 수 있는 가장 짧은 거리보다 가까이 갈 수 없다.
    const double reach = math::Max(distance, math::Abs(upperLength - lowerLength));
    const double product = 2.0 * upperLength * reach;
    const double cosine =
        product > math::SmallNumber<double>
            ? math::Clamp((upperLength * upperLength + reach * reach - lowerLength * lowerLength) /
                              product,
                          -1.0, 1.0)
            : 0.0;
    const double sine = math::Sqrt(math::Max(0.0, 1.0 - cosine * cosine));
    joint = root + (direction * cosine + bend * sine) * upperLength;
    end = root + direction * reach;
}

} // namespace rocks::ik_detail
