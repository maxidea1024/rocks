#include "RigAim.h"

#include "RigNumbers.h"
#include "RigSpatialMath.h"

#include <ControlRig/RigTransformMath.h>
#include <Core/Math/MathUtility.h>

namespace rocks::rig_nodes {

namespace {

// 길이를 1로 한다. 너무 짧으면 거짓이다.
bool TakeDirection(Vec3d& value) noexcept {
    const double length = LengthOf(ReadNumbers(RigValueType::Vec3, &value));
    if (!(length > NearlyZeroLength) || !math::IsFinite(length)) {
        return false;
    }

    value = value / length;
    return true;
}

// 단위 벡터 axis에 수직인 성분이다.
Vec3d WithoutAxis(const Vec3d& value, const Vec3d& axis) noexcept {
    return value - axis * Dot(value, axis);
}

// from을 to로 돌리는 가장 짧은 회전의 ratio배다. 정반대면 hinge를 축으로 돈다.
Quatd TurnToward(const Vec3d& from, const Vec3d& to, const Vec3d& hinge, double ratio) noexcept {
    if (Dot(from, to) < 0.0 && Cross(from, to).Length() <= NearlyZeroNumber) {
        Vec3d axis = WithoutAxis(hinge, from);
        if (TakeDirection(axis)) {
            return RotationAround(axis, math::Pi<double> * ratio);
        }
    }

    return ScaledRotation(RotationBetweenNormals(from, to), ratio);
}

} // namespace

RigAimGoal RigAimGoal::PlacedIn(const Transform3d& space) const noexcept {
    const Vec3d turned = space.rotation.RotateVector(value);
    return RigAimGoal{kind == RigTargetKind::Position ? turned + space.translation : turned, kind};
}

bool ReadAimAxis(RigNodeContext& context, const RigValueView& value, Vec3d& out) noexcept {
    out = value.Get<Vec3d>();
    return RequireDirection(context, out);
}

bool ReadAimAxes(RigNodeContext& context, const RigValueView& primary,
                 const RigValueView& secondary, RigAimAxes& out) noexcept {
    if (!ReadAimAxis(context, primary, out.primary)) {
        return false;
    }

    if (secondary.Get<Vec3d>() == Vec3d()) {
        out.secondaryWeight = 0.0;
        return true;
    }

    return ReadAimAxis(context, secondary, out.secondary);
}

bool ReadAimGoal(RigNodeContext& context, const RigValueView& value, RigTargetKind kind,
                 RigAimGoal& out) noexcept {
    out = RigAimGoal{value.Get<Vec3d>(), kind};
    if (!out.value.IsFinite()) {
        context.Fail(RigNodeError::NotFinite);
        return false;
    }

    return true;
}

Quatd AimRotation(const Quatd& rotation, const Vec3d& place, const RigAimAxes& axes,
                  const RigAimGoal& target, const RigAimGoal& up) noexcept {
    Quatd turned = rotation;
    Vec3d forward = target.DirectionFrom(place);
    if (axes.primaryWeight > 0.0 && TakeDirection(forward)) {
        const Quatd turn = TurnToward(turned.RotateVector(axes.primary), forward,
                                      turned.RotateVector(axes.secondary), axes.primaryWeight);
        turned = NormalizedRigRotation(turn * turned);
    }

    Vec3d upward = up.DirectionFrom(place);
    if (axes.secondaryWeight <= 0.0 || !TakeDirection(upward)) {
        return turned;
    }

    // 첫째 축에 수직인 면에서만 굴린다. 겨눈 방향은 그대로다.
    const Vec3d roll = turned.RotateVector(axes.primary);
    Vec3d from = WithoutAxis(turned.RotateVector(axes.secondary), roll);
    Vec3d to = WithoutAxis(upward, roll);
    if (!TakeDirection(from) || !TakeDirection(to)) {
        return turned;
    }

    const double angle = math::Atan2(Dot(Cross(from, to), roll), Dot(from, to));
    return NormalizedRigRotation(RotationAround(roll, angle * axes.secondaryWeight) * turned);
}

Quatd TurnFromFrame(const RigAimAxes& axes) noexcept {
    return AimRotation(Quatd::Identity(), Vec3d(), axes,
                       RigAimGoal{Vec3d(1.0, 0.0, 0.0), RigTargetKind::Direction},
                       RigAimGoal{Vec3d(0.0, 0.0, 1.0), RigTargetKind::Direction});
}

} // namespace rocks::rig_nodes
