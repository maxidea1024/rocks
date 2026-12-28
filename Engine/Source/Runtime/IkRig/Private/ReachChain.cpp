#include "ReachChain.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/VectorUtility.h>
#include <IkRig/IkMath.h>

namespace rocks::ik_detail {

namespace {

using ik_math::SafeNormal;

// 관절이 이보다 많고 slop이 이보다 크면 앞뒤로 당긴 결과의 평균을 쓴다.
constexpr usize AveragePullJoints = 3;
constexpr double AveragePullSlop = 1.0;
// 한 번 되풀이한 뒤에도 남은 거리가 앞의 이 비율보다 크면 걸음 제한에 걸린 것으로 본다.
constexpr double StalledProgress = 0.99;
// 제한 없이 풀 때는 이 비율보다 크면 더 가까이 갈 수 없는 것으로 본다.
constexpr double SettledProgress = 0.9999;

// 되풀이하는 동안 함께 쓰는 값이다.
struct ReachState {
    Span<const double> lengths;
    Span<const Vec3d> planes;
    // 뿌리에서 목표로 가는 방향이다(단위). 겹친 관절을 펼 때만 쓴다.
    Vec3d straightDirection = Vec3d::Up();
    double stepAlpha = 0.0;
    // 끝을 옮길 때 다른 관절을 지나치지 않게 한다.
    bool limitsStep = true;
    double cosMinAngle = 1.0;
    double sinMinAngle = 0.0;
    bool limitsRotation = false;
};

// 사슬이 놓인 평면의 수직 방향이다. 모든 관절이 한 선 위면 위쪽이다.
Vec3d ChainPlaneNormal(Span<const Vec3d> joints, const Vec3d& goal) noexcept {
    const Vec3d direction = SafeNormal(goal - joints[0]);
    for (usize joint = 1; joint < joints.Size(); ++joint) {
        const Vec3d normal = SafeNormal(Cross(direction, SafeNormal(joints[joint] - joints[0])));
        if (normal != Vec3d::Zero()) {
            return normal;
        }
    }

    return Vec3d::Up();
}

// 관절 joint에서 본 anchor 쪽 뼈를 기준으로 moved 쪽 뼈가 너무 접히거나 반대로 꺾였으면 고친다.
// side는 moved가 anchor의 어느 쪽에 있어야 하는지다(1 또는 −1).
void LimitJoint(Span<Vec3d> joints, usize joint, usize anchor, usize moved, double movedLength,
                double side, const ReachState& reach) noexcept {
    const Vec3d pivot = joints[joint];
    const Vec3d anchorAxis = SafeNormal(joints[anchor] - pivot);
    const Vec3d sideAxis = Cross(reach.planes[joint], anchorAxis) * side;
    const Vec3d movedAxis = SafeNormal(joints[moved] - pivot);
    const double cosine = Dot(movedAxis, anchorAxis);
    if (Dot(movedAxis, sideAxis) >= 0.0 && cosine <= reach.cosMinAngle) {
        return;
    }

    // 접혔으면 가장 좁은 각까지 벌리고, 반대로 꺾였으면 곧게 편다.
    joints[moved] =
        cosine > 0.0
            ? pivot + (anchorAxis * reach.cosMinAngle + sideAxis * reach.sinMinAngle) * movedLength
            : pivot - anchorAxis * movedLength;
}

// joints[end]를 target 쪽으로 옮긴다. 사슬을 접는 쪽이면 다른 관절을 지나치지 않게 조금만 옮긴다.
void StepChainEnd(Span<Vec3d> joints, usize end, const Vec3d& target,
                  const ReachState& reach) noexcept {
    const Vec3d origin = joints[end];
    const Vec3d direction =
        (target - origin).NormalizedOr(Vec3d::Zero(), math::SmallNumber<double>);
    double step = Distance(target, origin);
    // 반대쪽 끝은 보지 않는다(UE와 같다).
    const usize ignored = end == 0 ? joints.Size() - 1 : 0;
    for (usize joint = 0; joint < joints.Size() && reach.limitsStep; ++joint) {
        const double ahead = Dot(joints[joint] - origin, direction);
        if (joint != ignored && ahead > 0.0) {
            step = math::Min(step, ahead * reach.stepAlpha);
        }
    }

    joints[end] = origin + direction * step;
}

// 이웃 관절에서 length만큼 떨어진 자리로 당긴다. 두 관절이 겹쳐 방향을 모르면 fallback 쪽으로 편다.
Vec3d PullJoint(const Vec3d& joint, const Vec3d& neighbor, double length,
                const Vec3d& fallback) noexcept {
    return neighbor + (joint - neighbor).NormalizedOr(fallback) * length;
}

// 끝을 목표로 옮기고 끝에서부터 뿌리 앞까지 잇는다(뿌리는 그대로다).
void ReachForward(Span<Vec3d> joints, const Vec3d& goal, const ReachState& reach) noexcept {
    StepChainEnd(joints, joints.Size() - 1, goal, reach);
    for (usize joint = joints.Size() - 2; joint > 0; --joint) {
        joints[joint] = PullJoint(joints[joint], joints[joint + 1], reach.lengths[joint + 1],
                                  -reach.straightDirection);
        if (reach.limitsRotation) {
            LimitJoint(joints, joint, joint + 1, joint - 1, reach.lengths[joint], 1.0, reach);
        }
    }
}

// 뿌리에서부터 끝 앞까지 잇는다(끝은 그대로다).
void PullFromRoot(Span<Vec3d> joints, const ReachState& reach) noexcept {
    for (usize joint = 1; joint + 1 < joints.Size(); ++joint) {
        joints[joint] = PullJoint(joints[joint], joints[joint - 1], reach.lengths[joint],
                                  reach.straightDirection);
        if (reach.limitsRotation) {
            LimitJoint(joints, joint, joint - 1, joint + 1, reach.lengths[joint + 1], -1.0, reach);
        }
    }
}

// 뿌리를 제자리로 옮기고 잇는다.
void ReachBackward(Span<Vec3d> joints, const Vec3d& root, const ReachState& reach) noexcept {
    StepChainEnd(joints, 0, root, reach);
    PullFromRoot(joints, reach);
}

// 앞뒤로 당긴 결과의 평균을 joints에 담는다.
void ReachAveraged(Span<Vec3d> joints, const Vec3d& goal, const Vec3d& root,
                   const ReachState& reach, const ReachChainWork& work) noexcept {
    const Span<Vec3d> forward = work.forward.Left(joints.Size());
    const Span<Vec3d> backward = work.backward.Left(joints.Size());
    for (usize joint = 0; joint < joints.Size(); ++joint) {
        forward[joint] = joints[joint];
        backward[joint] = joints[joint];
    }

    ReachForward(forward, goal, reach);
    ReachBackward(backward, root, reach);
    for (usize joint = 0; joint < joints.Size(); ++joint) {
        joints[joint] = (forward[joint] + backward[joint]) * 0.5;
    }
}

// 뿌리를 제자리에 두고 뼈의 길이를 모두 맞춘 사슬을 settled에 담는다. 평균을 낸 사슬은 길이가
// 맞지 않고, 접는 중인 사슬은 뿌리가 제자리로 다 돌아오지 못했을 수 있다.
void SettleChain(Span<const Vec3d> joints, Span<Vec3d> settled, const Vec3d& root,
                 const ReachState& reach, bool isAveraged) noexcept {
    const usize last = joints.Size() - 1;
    for (usize joint = 0; joint <= last; ++joint) {
        settled[joint] = joints[joint];
    }

    settled[0] = root;
    if (isAveraged || !joints[0].Equals(root, math::KindaSmallNumber<double>)) {
        PullFromRoot(settled, reach);
    }

    settled[last] =
        PullJoint(settled[last], settled[last - 1], reach.lengths[last], reach.straightDirection);
}

// 각도 제한에 쓸 축을 정한다. 지금 굽은 쪽이 양의 각이 되게 한다.
void OrientPlanes(Span<const Vec3d> joints, const Vec3d& goal, Span<Vec3d> planes) noexcept {
    const Vec3d normal = ChainPlaneNormal(joints, goal);
    for (usize joint = 1; joint + 1 < joints.Size(); ++joint) {
        const Vec3d childAxis = SafeNormal(joints[joint + 1] - joints[joint]);
        const Vec3d parentAxis = SafeNormal(joints[joint - 1] - joints[joint]);
        planes[joint] = Dot(parentAxis, Cross(normal, childAxis)) > 0.0 ? normal : -normal;
    }
}

} // namespace

void SolveReachChain(Span<Vec3d> joints, const Vec3d& goal, const ReachChainOptions& options,
                     const ReachChainWork& work) noexcept {
    ReachState reach;
    reach.lengths = work.lengths;
    reach.planes = work.planes;
    reach.stepAlpha = options.stepAlpha;
    reach.limitsStep = options.limitsStep;
    reach.cosMinAngle = math::Cos(options.minimumAngle);
    reach.sinMinAngle = math::Sin(options.minimumAngle);
    reach.limitsRotation = options.limitsRotation;
    const usize last = joints.Size() - 1;
    const Vec3d root = joints[0];
    if (reach.limitsRotation) {
        OrientPlanes(joints, goal, work.planes);
    }

    reach.straightDirection =
        (goal - root).NormalizedOr((joints[last] - root).NormalizedOr(Vec3d::Up()));
    double slop = Distance(joints[last], goal);
    double remaining = slop;
    // 사슬을 통째로 목표 쪽으로 옮겨 앞뒤가 당기는 몫을 나눈다.
    const Vec3d offset = (goal - joints[last]) * options.pullDistribution;
    for (Vec3d& joint : joints) {
        joint += offset;
    }

    const Span<Vec3d> settled = work.settled.Left(joints.Size());
    for (int32 iteration = 0; iteration < options.maxIterations; ++iteration) {
        const bool isAveraged = options.averagesPull && reach.limitsStep &&
                                joints.Size() > AveragePullJoints && slop > AveragePullSlop;
        if (isAveraged) {
            ReachAveraged(joints, goal, root, reach, work);
        } else {
            ReachForward(joints, goal, reach);
            ReachBackward(joints, root, reach);
        }

        SettleChain(joints, settled, root, reach, isAveraged);
        const double missed = Distance(settled[last], goal);
        if (missed <= options.precision) {
            break;
        }

        // 양 끝이 제자리에서 벗어난 거리와 길이를 맞춘 뒤 목표까지의 거리를 함께 본다.
        slop = Distance(joints[last], goal) + Distance(joints[0], root);
        const double previous = remaining;
        remaining = slop + missed;
        if (reach.limitsStep) {
            // 옮기는 방향에 수직인 관절이 있으면 걸음 제한이 0으로 줄어 닿을 수 있어도 나아가지
            // 못한다. 제한 없이 이어 푼다.
            reach.limitsStep = iteration == 0 || remaining <= previous * StalledProgress;
        } else if (remaining > previous * SettledProgress) {
            break;
        }
    }

    for (usize joint = 0; joint < joints.Size(); ++joint) {
        joints[joint] = settled[joint];
    }
}

} // namespace rocks::ik_detail
