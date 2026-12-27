#include "IkChainBend.h"

#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/VectorUtility.h>
#include <IkRig/IkMath.h>
#include <IkRig/LimbIk.h>

namespace rocks {

namespace {

using ik_detail::MinimumBendOffset;
using ik_detail::StraightLimbBend;
using ik_math::AxisOf;
using ik_math::SafeNormal;

// 허벅지와 다리의 방향이 이보다 나란하면 굽은 쪽을 믿지 않는다.
constexpr double StraightLimbDot = 0.99;
// 관절이 이보다 많고 slop이 이보다 크면 앞뒤로 당긴 결과의 평균을 쓴다.
constexpr usize AveragePullJoints = 3;
constexpr double AveragePullSlop = 1.0;
// 한 번 되풀이한 뒤에도 남은 거리가 앞의 이 비율보다 크면 걸음 제한에 걸린 것으로 본다.
constexpr double StalledProgress = 0.99;
// 제한 없이 풀 때는 이 비율보다 크면 더 가까이 갈 수 없는 것으로 본다.
constexpr double SettledProgress = 0.9999;
constexpr float MaximumMinRotationAngle = 90.0f;
constexpr int32 MaximumLimbIterations = 100;

// 넷 이상의 관절을 되풀이해 푸는 데 함께 쓰는 값이다.
struct LimbReach {
    Span<const double> lengths;
    Span<const Vec3d> planes;
    // 엉덩이에서 발로 가는 방향이다(단위). 겹친 관절을 펼 때만 쓴다.
    Vec3d straightDirection = Vec3d::Up();
    double stepAlpha = 0.0;
    // 끝을 옮길 때 다른 관절을 지나치지 않게 한다.
    bool limitsStep = true;
    double cosMinAngle = 1.0;
    double sinMinAngle = 0.0;
    bool limitsRotation = false;
};

// 무릎이 다리의 선에서 벗어날 방향이다(단위, limbDirection에 수직).
Vec3d LimbBendDirection(const Vec3d& hipToKnee, const Vec3d& limbDirection, double upperLength,
                        const Quatd& startRotation, IkAxis hingeAxis,
                        LimbBendMemory* memory) noexcept {
    const Vec3d bend = (hipToKnee - ProjectOntoUnit(hipToKnee, limbDirection))
                           .NormalizedOr(Vec3d::Zero(), MinimumBendOffset);
    const bool hasBend = bend != Vec3d::Zero();
    if (hingeAxis == IkAxis::None) {
        return hasBend ? bend : StraightLimbBend(limbDirection, startRotation);
    }

    const Vec3d reference = SafeNormal(Cross(AxisOf(startRotation, hingeAxis), limbDirection));
    if (hasBend && Dot(hipToKnee, limbDirection) < StraightLimbDot * upperLength) {
        if (memory != nullptr) {
            *memory = {bend, reference};
        }

        return bend;
    }

    if (memory != nullptr && memory->bendDirection != Vec3d::Zero() &&
        memory->reference != Vec3d::Zero() && reference != Vec3d::Zero()) {
        const Vec3d turned = math::FindBetweenNormals(memory->reference, reference)
                                 .RotateVector(memory->bendDirection);
        const Vec3d remembered = SafeNormal(turned - ProjectOntoUnit(turned, limbDirection));
        if (remembered != Vec3d::Zero()) {
            return remembered;
        }
    }

    if (hasBend) {
        return bend;
    }

    return reference != Vec3d::Zero() ? reference : StraightLimbBend(limbDirection, startRotation);
}

// 관절 셋을 바로 푼다. 본의 길이가 모두 0이면 거짓이다.
bool SolveTwoBoneLimb(Span<Vec3d> joints, const Vec3d& goal, const Quatd& startRotation,
                      IkAxis hingeAxis, Span<const double> lengths,
                      LimbBendMemory* memory) noexcept {
    const Vec3d hip = joints[0];
    const Vec3d hipToKnee = joints[1] - hip;
    const double upper = lengths[1];
    const double lower = lengths[2];
    Vec3d direction = SafeNormal(goal - hip);
    if (direction == Vec3d::Zero()) {
        // 목표가 엉덩이에 있으면 다리가 있던 쪽으로 접는다.
        direction = SafeNormal(joints[2] - hip);
    }

    if (direction == Vec3d::Zero()) {
        direction = SafeNormal(hipToKnee);
    }

    if (direction == Vec3d::Zero()) {
        return false;
    }

    const double distance = Distance(goal, hip);
    if (distance >= upper + lower) {
        joints[1] = hip + direction * upper;
        joints[2] = joints[1] + direction * lower;
        return true;
    }

    // 두 뼈로 만들 수 있는 가장 짧은 거리보다 가까이 갈 수 없다.
    const double reach = math::Max(distance, math::Abs(upper - lower));
    const double product = 2.0 * upper * reach;
    const double cosine =
        product > math::SmallNumber<double>
            ? math::Clamp((upper * upper + reach * reach - lower * lower) / product, -1.0, 1.0)
            : 0.0;
    const double sine = math::Sqrt(math::Max(0.0, 1.0 - cosine * cosine));
    const Vec3d bend =
        LimbBendDirection(hipToKnee, direction, upper, startRotation, hingeAxis, memory);
    joints[1] = hip + (direction * cosine + bend * sine) * upper;
    joints[2] = hip + direction * reach;
    return true;
}

// 다리가 놓인 평면의 수직 방향이다. 모든 관절이 한 선 위면 위쪽이다.
Vec3d LimbPlaneNormal(Span<const Vec3d> joints, const Vec3d& goal) noexcept {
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
void LimitLimbJoint(Span<Vec3d> joints, usize joint, usize anchor, usize moved, double movedLength,
                    double side, const LimbReach& reach) noexcept {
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
void StepLimbEnd(Span<Vec3d> joints, usize end, const Vec3d& target,
                 const LimbReach& reach) noexcept {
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
Vec3d PullLimbJoint(const Vec3d& joint, const Vec3d& neighbor, double length,
                    const Vec3d& fallback) noexcept {
    return neighbor + (joint - neighbor).NormalizedOr(fallback) * length;
}

// 발을 목표로 옮기고 발에서부터 무릎까지 잇는다(엉덩이는 그대로다).
void ReachLimbForward(Span<Vec3d> joints, const Vec3d& goal, const LimbReach& reach) noexcept {
    StepLimbEnd(joints, joints.Size() - 1, goal, reach);
    for (usize joint = joints.Size() - 2; joint > 0; --joint) {
        joints[joint] = PullLimbJoint(joints[joint], joints[joint + 1], reach.lengths[joint + 1],
                                      -reach.straightDirection);
        if (reach.limitsRotation) {
            LimitLimbJoint(joints, joint, joint + 1, joint - 1, reach.lengths[joint], 1.0, reach);
        }
    }
}

// 엉덩이에서부터 발 앞까지 잇는다(발은 그대로다).
void PullLimbFromHip(Span<Vec3d> joints, const LimbReach& reach) noexcept {
    for (usize joint = 1; joint + 1 < joints.Size(); ++joint) {
        joints[joint] = PullLimbJoint(joints[joint], joints[joint - 1], reach.lengths[joint],
                                      reach.straightDirection);
        if (reach.limitsRotation) {
            LimitLimbJoint(joints, joint, joint - 1, joint + 1, reach.lengths[joint + 1], -1.0,
                           reach);
        }
    }
}

// 엉덩이를 제자리로 옮기고 잇는다.
void ReachLimbBackward(Span<Vec3d> joints, const Vec3d& hip, const LimbReach& reach) noexcept {
    StepLimbEnd(joints, 0, hip, reach);
    PullLimbFromHip(joints, reach);
}

// 앞뒤로 당긴 결과의 평균을 joints에 담는다.
void ReachLimbAveraged(Span<Vec3d> joints, const Vec3d& goal, const Vec3d& hip,
                       const LimbReach& reach, LimbIkScratch& scratch) noexcept {
    const Span<Vec3d> forward = scratch.forward.View().Left(joints.Size());
    const Span<Vec3d> backward = scratch.backward.View().Left(joints.Size());
    for (usize joint = 0; joint < joints.Size(); ++joint) {
        forward[joint] = joints[joint];
        backward[joint] = joints[joint];
    }

    ReachLimbForward(forward, goal, reach);
    ReachLimbBackward(backward, hip, reach);
    for (usize joint = 0; joint < joints.Size(); ++joint) {
        joints[joint] = (forward[joint] + backward[joint]) * 0.5;
    }
}

// 엉덩이를 제자리에 두고 뼈의 길이를 모두 맞춘 사슬을 settled에 담는다. 평균을 낸 사슬은 길이가
// 맞지 않고, 접는 중인 사슬은 엉덩이가 제자리로 다 돌아오지 못했을 수 있다.
void SettleLimb(Span<const Vec3d> joints, Span<Vec3d> settled, const Vec3d& hip,
                const LimbReach& reach, bool isAveraged) noexcept {
    const usize last = joints.Size() - 1;
    for (usize joint = 0; joint <= last; ++joint) {
        settled[joint] = joints[joint];
    }

    settled[0] = hip;
    if (isAveraged || !joints[0].Equals(hip, math::KindaSmallNumber<double>)) {
        PullLimbFromHip(settled, reach);
    }

    settled[last] = PullLimbJoint(settled[last], settled[last - 1], reach.lengths[last],
                                  reach.straightDirection);
}

// 각도 제한에 쓸 축을 정한다. 지금 굽은 쪽이 양의 각이 되게 한다.
void OrientLimbPlanes(Span<const Vec3d> joints, const Vec3d& goal, Span<Vec3d> planes) noexcept {
    const Vec3d normal = LimbPlaneNormal(joints, goal);
    for (usize joint = 1; joint + 1 < joints.Size(); ++joint) {
        const Vec3d childAxis = SafeNormal(joints[joint + 1] - joints[joint]);
        const Vec3d parentAxis = SafeNormal(joints[joint - 1] - joints[joint]);
        planes[joint] = Dot(parentAxis, Cross(normal, childAxis)) > 0.0 ? normal : -normal;
    }
}

// 접어야 하는데 거의 곧은 다리를 조금 굽힌다.
void BendStraightLimb(Span<Vec3d> joints, const Vec3d& goal, const Quatd& startRotation,
                      IkAxis hingeAxis, double chainLength) noexcept {
    const Vec3d direction = SafeNormal(goal - joints[0]);
    if (direction == Vec3d::Zero() || Distance(goal, joints[0]) >= chainLength) {
        return;
    }

    double offset = 0.0;
    const Vec3d knee = joints[ik_detail::FarthestFromLine(joints, goal, offset)] - joints[0];
    const Vec3d bend =
        LimbBendDirection(knee, direction, knee.Length(), startRotation, hingeAxis, nullptr);
    ik_detail::BendStraightChain(joints, bend, offset, chainLength);
}

// 관절 넷 이상을 되풀이해 푼다(FABRIK).
void SolveLongLimb(Span<Vec3d> joints, const Vec3d& goal, const Quatd& startRotation,
                   double chainLength, const LimbIkOptions& options,
                   LimbIkScratch& scratch) noexcept {
    const double minAngle = math::DegreesToRadians(
        static_cast<double>(math::Clamp(options.minRotationAngle, 0.0f, MaximumMinRotationAngle)));
    LimbReach reach;
    reach.lengths = scratch.lengths.View();
    reach.planes = scratch.planes.View();
    reach.stepAlpha = options.reachStepAlpha;
    reach.cosMinAngle = math::Cos(minAngle);
    reach.sinMinAngle = math::Sin(minAngle);
    reach.limitsRotation = options.limitsRotation;
    const usize last = joints.Size() - 1;
    const Vec3d hip = joints[0];
    BendStraightLimb(joints, goal, startRotation, options.hingeAxis, chainLength);
    if (reach.limitsRotation) {
        OrientLimbPlanes(joints, goal, scratch.planes.View());
    }

    reach.straightDirection =
        (goal - hip).NormalizedOr((joints[last] - hip).NormalizedOr(Vec3d::Up()));
    const double precision =
        math::Max(static_cast<double>(options.reachPrecision), math::KindaSmallNumber<double>);
    double slop = Distance(joints[last], goal);
    double remaining = slop;
    // 사슬을 통째로 목표 쪽으로 옮겨 앞뒤가 당기는 몫을 나눈다.
    const Vec3d offset = (goal - joints[last]) * static_cast<double>(options.pullDistribution);
    for (Vec3d& joint : joints) {
        joint += offset;
    }

    const Span<Vec3d> settled = scratch.settled.View().Left(joints.Size());
    const int32 iterations = math::Clamp(options.maxIterations, 1, MaximumLimbIterations);
    for (int32 iteration = 0; iteration < iterations; ++iteration) {
        const bool isAveraged = options.averagesPull && reach.limitsStep &&
                                joints.Size() > AveragePullJoints && slop > AveragePullSlop;
        if (isAveraged) {
            ReachLimbAveraged(joints, goal, hip, reach, scratch);
        } else {
            ReachLimbForward(joints, goal, reach);
            ReachLimbBackward(joints, hip, reach);
        }

        SettleLimb(joints, settled, hip, reach, isAveraged);
        const double missed = Distance(settled[last], goal);
        if (missed <= precision) {
            break;
        }

        // 양 끝이 제자리에서 벗어난 거리와 길이를 맞춘 뒤 목표까지의 거리를 함께 본다.
        slop = Distance(joints[last], goal) + Distance(joints[0], hip);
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

} // namespace

Result<void> LimbIkScratch::Reserve(usize jointCount) noexcept {
    if (auto sized = lengths.TryResize(jointCount); !sized) {
        return sized;
    }

    // 관절이 셋이면 바로 풀므로 길이만 쓴다.
    const usize reachCount = jointCount > AveragePullJoints ? jointCount : 0;
    if (auto sized = planes.TryResize(reachCount); !sized) {
        return sized;
    }

    if (auto sized = forward.TryResize(reachCount); !sized) {
        return sized;
    }

    if (auto sized = backward.TryResize(reachCount); !sized) {
        return sized;
    }

    return settled.TryResize(reachCount);
}

bool SolveLimb(Span<Vec3d> joints, const Vec3d& goal, const Quatd& startRotation,
               const LimbIkOptions& options, LimbIkScratch& scratch,
               LimbBendMemory* memory) noexcept {
    ROCKS_ASSERT(joints.Size() >= 3 && scratch.lengths.Size() >= joints.Size());
    const bool isTwoBone = joints.Size() == 3;
    const bool limitsRotation = options.limitsRotation && !isTwoBone;
    if (!limitsRotation &&
        joints.Last().Equals(goal, static_cast<double>(options.reachPrecision))) {
        return false;
    }

    double total = 0.0;
    scratch.lengths[0] = 0.0;
    for (usize joint = 1; joint < joints.Size(); ++joint) {
        scratch.lengths[joint] = Distance(joints[joint], joints[joint - 1]);
        total += scratch.lengths[joint];
    }

    if (total <= math::KindaSmallNumber<double>) {
        return false;
    }

    if (isTwoBone) {
        return SolveTwoBoneLimb(joints, goal, startRotation, options.hingeAxis,
                                scratch.lengths.View(), memory);
    }

    SolveLongLimb(joints, goal, startRotation, total, options, scratch);
    return true;
}

} // namespace rocks
