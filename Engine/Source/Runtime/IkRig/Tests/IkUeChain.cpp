#include "IkUeChain.h"

#include <Core/Math/MathUtility.h>

namespace rocks::ik_test {

namespace {

constexpr double KindaSmall = 1.0e-4;

Vec3d Toward(const Vec3d& from, const Vec3d& to, double length) noexcept {
    return from + (to - from) / Distance(to, from) * length;
}

void ReferenceTurn(Span<CcdIkJoint> joints, usize index, const Vec3d& target,
                   double limit) noexcept {
    const Vec3d pivot = joints[index].position;
    const Vec3d toEnd = (joints.Last().position - pivot).NormalizedOr(Vec3d::Zero());
    const Vec3d toTarget = (target - pivot).NormalizedOr(Vec3d::Zero());
    const double angle = math::Min(math::Acos(math::Clamp(Dot(toEnd, toTarget), -1.0, 1.0)), limit);
    const Vec3d axis = Cross(toEnd, toTarget).NormalizedOr(Vec3d::Zero());
    if (angle <= KindaSmall || axis == Vec3d::Zero()) {
        return;
    }

    const Quatd turn = Quatd::FromUnitAxisAngle(axis, angle);
    for (usize child = index; child < joints.Size(); ++child) {
        joints[child].position = pivot + turn.RotateVector(joints[child].position - pivot);
        joints[child].rotation = turn * joints[child].rotation;
    }
}

} // namespace

void ReferenceSolveFabrik(Span<Vec3d> joints, Span<const double> lengths, const Vec3d& target,
                          double precision, int32 maxIterations) noexcept {
    double reach = 0.0;
    for (usize joint = 1; joint < joints.Size(); ++joint) {
        reach += lengths[joint];
    }

    const usize last = joints.Size() - 1;
    if (Distance(joints[0], target) > reach) {
        for (usize joint = 1; joint <= last; ++joint) {
            joints[joint] = Toward(joints[joint - 1], target, lengths[joint]);
        }

        return;
    }

    double slop = Distance(joints[last], target);
    if (slop <= precision) {
        return;
    }

    joints[last] = target;
    for (int32 iteration = 0; slop > precision && iteration < maxIterations; ++iteration) {
        for (usize joint = last - 1; joint > 0; --joint) {
            joints[joint] = Toward(joints[joint + 1], joints[joint], lengths[joint + 1]);
        }

        for (usize joint = 1; joint < last; ++joint) {
            joints[joint] = Toward(joints[joint - 1], joints[joint], lengths[joint]);
        }

        slop = math::Abs(lengths[last] - Distance(joints[last - 1], target));
    }

    joints[last] = Toward(joints[last - 1], joints[last], lengths[last]);
}

void ReferenceSolveCcd(Span<CcdIkJoint> joints, const Vec3d& target, double precision,
                       int32 maxIterations, bool startsFromTail, double limit) noexcept {
    const usize count = joints.Size() - 1;
    for (int32 iteration = 0; iteration < maxIterations; ++iteration) {
        if (Distance(joints.Last().position, target) <= precision) {
            return;
        }

        for (usize step = 0; step < count; ++step) {
            ReferenceTurn(joints, startsFromTail ? count - 1 - step : step, target, limit);
        }
    }
}

} // namespace rocks::ik_test
