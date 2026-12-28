#include "IkChainBend.h"
#include "ReachChain.h"
#include "TwoBoneMath.h"

#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/VectorUtility.h>
#include <IkRig/ChainIk.h>
#include <IkRig/IkMath.h>
#include <IkRig/TwoBoneIk.h>

namespace rocks {

namespace {

using ik_math::SafeNormal;

// 거의 곧은 사슬을 조금 굽힌다. 목표가 아니라 사슬의 선에서 벗어난 거리를 본다. 목표의 선에서 보면
// 목표가 조금만 비켜나도 굽은 것으로 보여 마지막 마디만 접힌다.
void BendChain(Span<Vec3d> joints, const Quatd& startRotation, double length) noexcept {
    const Vec3d direction = SafeNormal(joints.Last() - joints[0]);
    if (direction == Vec3d::Zero()) {
        return;
    }

    double offset = 0.0;
    const usize farthest = ik_detail::FarthestFromLine(joints, joints.Last(), offset);
    const Vec3d away = joints[farthest] - joints[0];
    Vec3d bend = (away - ProjectOntoUnit(away, direction))
                     .NormalizedOr(Vec3d::Zero(), ik_detail::MinimumBendOffset);
    if (bend == Vec3d::Zero()) {
        bend = ik_detail::StraightLimbBend(direction, startRotation);
    }

    ik_detail::BendStraightChain(joints, bend, offset, length);
}

// 마디를 direction 쪽으로 amount(0–1)만큼 편다. 길이는 lengths로 맞춘다.
void Straighten(Span<Vec3d> joints, Span<const double> lengths, const Vec3d& direction,
                double amount) noexcept {
    Vec3d previous = joints[0];
    for (usize joint = 1; joint < joints.Size(); ++joint) {
        const Vec3d segment = SafeNormal(joints[joint] - previous);
        previous = joints[joint];
        joints[joint] = joints[joint - 1] +
                        Lerp(segment, direction, amount).NormalizedOr(direction) * lengths[joint];
    }
}

void SolveThreeJoints(Span<Vec3d> joints, Span<const double> lengths, const Vec3d& goal,
                      const Quatd& startRotation) noexcept {
    TwoBoneIkInput input;
    input.root = joints[0];
    input.joint = joints[1];
    input.end = joints[2];
    input.goal = goal;
    input.rootRotation = startRotation;
    input.upperLength = lengths[1];
    input.lowerLength = lengths[2];
    TwoBoneIkResult result;
    if (SolveTwoBoneIk(input, result)) {
        joints[1] = result.joint;
        joints[2] = result.end;
    }
}

} // namespace

double SolveChainIk(Span<Vec3d> joints, Span<const double> lengths, const Vec3d& goal,
                    const Quatd& startRotation, const ChainIkOptions& options,
                    Span<Vec3d> work) noexcept {
    ROCKS_ASSERT(joints.Size() >= 2 && lengths.Size() == joints.Size() &&
                 work.Size() >= joints.Size());
    const double missed = Distance(joints.Last(), goal);
    if (missed <= options.precision) {
        return missed;
    }

    double length = 0.0;
    for (usize joint = 1; joint < joints.Size(); ++joint) {
        length += lengths[joint];
    }

    if (length <= math::KindaSmallNumber<double>) {
        return missed;
    }

    const Vec3d root = joints[0];
    const double distance = Distance(goal, root);
    const Vec3d direction =
        ik_detail::TwoBoneDirection(root, root + startRotation.GetAxisX(), joints.Last(), goal);
    const double beyond = math::Max(distance - length, 0.0);
    if (joints.Size() == 2 || beyond > options.precision) {
        Straighten(joints, lengths, direction, 1.0);
        return Distance(joints.Last(), goal);
    }

    if (joints.Size() == 3) {
        SolveThreeJoints(joints, lengths, goal, startRotation);
        return Distance(joints.Last(), goal);
    }

    ik_detail::ReachChainOptions reach;
    reach.precision = math::Max(options.precision, 0.0);
    reach.maxIterations = math::Max(options.maxIterations, 1);
    BendChain(joints, startRotation, length);
    ik_detail::SolveReachChain(joints, beyond > 0.0 ? root + direction * length : goal, reach,
                               {lengths, work, {}, {}, {}});
    // 끝이 정밀도만큼 모자란 사슬은 가운데가 꽤 굽어 있다. 닿지 않게 되는 순간 곧게 펴면 튀므로
    // 정밀도만큼의 거리를 두고 편다.
    if (beyond > 0.0) {
        Straighten(joints, lengths, direction, beyond / options.precision);
    }

    return Distance(joints.Last(), goal);
}

} // namespace rocks
