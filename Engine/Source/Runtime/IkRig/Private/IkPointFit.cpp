#include "IkPointFit.h"

#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <IkRig/IkMath.h>

namespace rocks::ik_detail {

namespace {

using ik_math::SafeNormal;

constexpr int32 MaximumFitSteps = 50;

} // namespace

Vec3d CenterOf(Span<const Vec3d> points) noexcept {
    Vec3d sum = Vec3d::Zero();
    for (const Vec3d& point : points) {
        sum += point;
    }

    return sum / static_cast<double>(points.Size());
}

Quatd FitRotation(Span<const Vec3d> from, Span<const Vec3d> to, const Vec3d& fromCenter,
                  const Vec3d& toCenter, const Quatd& start) noexcept {
    ROCKS_ASSERT(from.Size() == to.Size());
    if (from.Size() <= 1) {
        return start;
    }

    // 방향의 짝마다 외적 행렬을 더한다. gradient[축]은 그 축의 행이다(Müller, "Meshless
    // Deformations Based on Shape Matching", 식 7).
    Vec3d gradient[3] = {};
    for (usize point = 0; point < from.Size(); ++point) {
        const Vec3d before = SafeNormal(from[point] - fromCenter);
        const Vec3d after = SafeNormal(to[point] - toCenter);
        gradient[0] += after * before.x;
        gradient[1] += after * before.y;
        gradient[2] += after * before.z;
    }

    // 행렬에서 회전만 뽑는다(Müller, "A Robust Method to Extract the Rotational Part of
    // Deformations", 식 7).
    Quatd rotation = start;
    for (int32 step = 0; step < MaximumFitSteps; ++step) {
        const Vec3d axes[3] = {rotation.GetAxisX(), rotation.GetAxisY(), rotation.GetAxisZ()};
        Vec3d turn = Vec3d::Zero();
        double agreement = 0.0;
        for (usize axis = 0; axis < 3; ++axis) {
            turn += Cross(axes[axis], gradient[axis]);
            agreement += Dot(axes[axis], gradient[axis]);
        }

        turn /= math::Abs(agreement) + math::SmallNumber<double>;
        const double angle = turn.Length();
        if (angle < math::SmallNumber<double>) {
            break;
        }

        auto next = (Quatd::FromUnitAxisAngle(turn / angle, angle) * rotation).TryNormalize();
        if (!next) {
            break;
        }

        rotation = next.Value();
    }

    return rotation;
}

} // namespace rocks::ik_detail
