#include "IkChainBend.h"
#include "IkPointFit.h"

#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/VectorUtility.h>
#include <IkRig/BranchedIk.h>
#include <IkRig/IkMath.h>

namespace rocks {

namespace {

using ik_math::SafeNormal;

// 남은 거리가 앞의 이 비율보다 크면 더 가까이 갈 수 없는 것으로 본다.
constexpr double SettledProgress = 0.9999;
// 자식들이 첫 자식의 축에서 벗어난 정도가 이보다 작으면 둘레로 도는 각을 정하지 않는다.
constexpr double KnownTurn = 1.0e-6;

// 나무의 모양과 길이다. 푸는 동안 바뀌지 않는다.
struct BranchTree {
    Span<const uint32> parents;
    Span<const double> lengths;
    Span<const BranchIkGoal> goals;
    // 두 관절이 겹쳐 방향을 모를 때 펴는 쪽이다(단위).
    Vec3d fallback;
};

double FarthestMiss(Span<const Vec3d> joints, Span<const BranchIkGoal> goals) noexcept {
    double missed = 0.0;
    for (const BranchIkGoal& goal : goals) {
        missed = math::Max(missed, Distance(joints[goal.joint], goal.position));
    }

    return missed;
}

// 관절이 갈라지거나 목표를 가지면 구간의 끝이다. 뿌리도 그렇다.
bool EndsSection(const BranchIkWork& work, uint32 joint) noexcept {
    return joint == 0 || work.hasGoal || work.childCount > 1;
}

// first의 자손으로 이어져 last에서 끝나는 거의 곧은 구간을 조금 굽힌다(IkChainBend.h).
void BendSection(Span<Vec3d> joints, const BranchTree& tree, uint32 first, uint32 last, usize count,
                 double length, const Quatd& rootRotation) noexcept {
    const Vec3d start = joints[first];
    const Vec3d direction = SafeNormal(joints[last] - start);
    if (count < 3 || direction == Vec3d::Zero()) {
        return;
    }

    Vec3d farthest;
    double offset = 0.0;
    for (uint32 joint = tree.parents[last]; joint != first; joint = tree.parents[joint]) {
        const Vec3d along = joints[joint] - start;
        const Vec3d away = along - ProjectOntoUnit(along, direction);
        if (away.Length() > offset) {
            farthest = away;
            offset = away.Length();
        }
    }

    const Vec3d bend = offset >= ik_detail::MinimumBendOffset
                           ? farthest / offset
                           : ik_detail::StraightLimbBend(direction, rootRotation);
    usize index = count - 2;
    for (uint32 joint = tree.parents[last]; joint != first; joint = tree.parents[joint]) {
        joints[joint] += bend * ik_detail::StraightChainPush(index, count, offset, length);
        --index;
    }
}

// 목표에 닿을 수 있는 구간 가운데 거의 곧은 것을 굽힌다. 닿지 않으면 어차피 곧게 편다.
void BendSections(Span<Vec3d> joints, const BranchTree& tree, const Quatd& rootRotation,
                  Span<BranchIkWork> work) noexcept {
    for (const BranchIkGoal& goal : tree.goals) {
        uint32 last = goal.joint;
        double reach = 0.0;
        while (last != 0) {
            uint32 first = last;
            double length = 0.0;
            usize count = 1;
            do {
                length += tree.lengths[first];
                first = tree.parents[first];
                ++count;
            } while (!EndsSection(work[first], first));

            reach += length;
            if (!work[last].isBent && Distance(goal.position, joints[first]) < reach) {
                work[last].isBent = true;
                BendSection(joints, tree, first, last, count, length, rootRotation);
            }

            last = first;
        }
    }
}

// 끝에서 뿌리로 당긴다. 목표가 있는 관절은 목표에 놓고, 나머지는 자식들이 바라는 자리의 평균에
// 놓는다.
void PullToGoals(Span<Vec3d> joints, const BranchTree& tree, Span<BranchIkWork> work) noexcept {
    for (BranchIkWork& state : work) {
        state.wanted = Vec3d::Zero();
        state.wantedCount = 0;
    }

    for (const BranchIkGoal& goal : tree.goals) {
        work[goal.joint].wanted = goal.position;
    }

    for (usize joint = joints.Size() - 1; joint > 0; --joint) {
        const BranchIkWork& state = work[joint];
        if (state.hasGoal) {
            joints[joint] = state.wanted;
        } else if (state.wantedCount != 0) {
            joints[joint] = state.wanted / static_cast<double>(state.wantedCount);
        } else {
            // 아래에 목표가 없다. 부모를 끌지 않고 따라간다.
            continue;
        }

        const uint32 parent = tree.parents[joint];
        BranchIkWork& above = work[parent];
        if (!above.hasGoal) {
            const Vec3d back = joints[parent] - joints[joint];
            above.wanted += joints[joint] + back.NormalizedOr(-tree.fallback) * tree.lengths[joint];
            ++above.wantedCount;
        }
    }
}

// 뿌리에서 끝으로 길이를 맞춰 잇는다.
void SettleFromRoot(Span<Vec3d> joints, const BranchTree& tree) noexcept {
    for (usize joint = 1; joint < joints.Size(); ++joint) {
        const Vec3d& parent = joints[tree.parents[joint]];
        joints[joint] =
            parent + (joints[joint] - parent).NormalizedOr(tree.fallback) * tree.lengths[joint];
    }
}

} // namespace

double SolveBranchedIk(Span<Vec3d> joints, Span<const uint32> parents, Span<const double> lengths,
                       Span<const BranchIkGoal> goals, const Quatd& rootRotation,
                       const ChainIkOptions& options, Span<BranchIkWork> work) noexcept {
    ROCKS_ASSERT(!joints.IsEmpty() && parents.Size() == joints.Size() &&
                 lengths.Size() == joints.Size() && work.Size() == joints.Size());
    double missed = FarthestMiss(joints, goals);
    if (missed <= options.precision) {
        return missed;
    }

    for (BranchIkWork& state : work) {
        state = {};
    }

    for (usize joint = 1; joint < joints.Size(); ++joint) {
        ROCKS_ASSERT(parents[joint] < joint);
        ++work[parents[joint]].childCount;
    }

    for (const BranchIkGoal& goal : goals) {
        ROCKS_ASSERT(goal.joint != 0 && goal.joint < joints.Size());
        work[goal.joint].hasGoal = true;
    }

    const BranchTree tree{parents, lengths, goals, rootRotation.GetAxisX()};
    BendSections(joints, tree, rootRotation, work);
    const int32 iterations = math::Max(options.maxIterations, 1);
    for (int32 iteration = 0; iteration < iterations; ++iteration) {
        PullToGoals(joints, tree, work);
        SettleFromRoot(joints, tree);
        const double previous = missed;
        missed = FarthestMiss(joints, goals);
        if (missed <= options.precision || (iteration > 0 && missed > previous * SettledProgress)) {
            break;
        }
    }

    return missed;
}

Quatd FitChildRotation(Span<const Vec3d> from, Span<const Vec3d> to, const Vec3d& fromCenter,
                       const Vec3d& toCenter) noexcept {
    ROCKS_ASSERT(from.Size() == to.Size());
    if (from.IsEmpty()) {
        return Quatd::Identity();
    }

    // 첫 자식을 맞춘 뒤 그 축 둘레로 나머지를 가장 잘 맞춘 회전에서 시작한다. 자식들이 반대로
    // 뒤집혀도 갇히지 않는다.
    Quatd start = ik_math::RotationBetween(from[0] - fromCenter, to[0] - toCenter);
    const Vec3d axis = SafeNormal(to[0] - toCenter);
    double sine = 0.0;
    double cosine = 0.0;
    for (usize point = 1; point < from.Size(); ++point) {
        const Vec3d before = start.RotateVector(SafeNormal(from[point] - fromCenter));
        const Vec3d after = SafeNormal(to[point] - toCenter);
        sine += Dot(axis, Cross(before, after));
        cosine += Dot(before, after) - Dot(before, axis) * Dot(after, axis);
    }

    // 자식들이 한 선 위면 둘레로 도는 각을 알 수 없다.
    if (axis != Vec3d::Zero() && math::Abs(sine) + math::Abs(cosine) > KnownTurn) {
        start = Quatd::FromUnitAxisAngle(axis, math::Atan2(sine, cosine)) * start;
    }

    return ik_detail::FitRotation(from, to, fromCenter, toCenter, start);
}

} // namespace rocks
