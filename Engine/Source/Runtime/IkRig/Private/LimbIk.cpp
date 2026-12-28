#include "IkChainBend.h"
#include "ReachChain.h"
#include "TwoBoneMath.h"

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
// 관절이 이보다 많으면 되풀이해 푼다.
constexpr usize TwoBoneJoints = 3;
constexpr float MaximumMinRotationAngle = 90.0f;
constexpr int32 MaximumLimbIterations = 100;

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
    const double upper = lengths[1];
    const double lower = lengths[2];
    const Vec3d direction = ik_detail::TwoBoneDirection(hip, joints[1], joints[2], goal);
    if (direction == Vec3d::Zero()) {
        return false;
    }

    const double distance = Distance(goal, hip);
    // 다 편 다리는 굽은 쪽을 새로 기억하지 않는다.
    const Vec3d bend =
        distance < upper + lower
            ? LimbBendDirection(joints[1] - hip, direction, upper, startRotation, hingeAxis, memory)
            : Vec3d::Zero();
    ik_detail::PlaceTwoBones(hip, direction, bend, upper, lower, distance, joints[1], joints[2]);
    return true;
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
    ik_detail::ReachChainOptions reach;
    reach.precision =
        math::Max(static_cast<double>(options.reachPrecision), math::KindaSmallNumber<double>);
    reach.maxIterations = math::Clamp(options.maxIterations, 1, MaximumLimbIterations);
    reach.limitsStep = true;
    reach.stepAlpha = options.reachStepAlpha;
    reach.averagesPull = options.averagesPull;
    reach.pullDistribution = options.pullDistribution;
    reach.limitsRotation = options.limitsRotation;
    reach.minimumAngle = math::DegreesToRadians(
        static_cast<double>(math::Clamp(options.minRotationAngle, 0.0f, MaximumMinRotationAngle)));
    BendStraightLimb(joints, goal, startRotation, options.hingeAxis, chainLength);
    ik_detail::SolveReachChain(joints, goal, reach,
                               {scratch.lengths.View(), scratch.settled.View(),
                                scratch.forward.View(), scratch.backward.View(),
                                scratch.planes.View()});
}

} // namespace

Result<void> LimbIkScratch::Reserve(usize jointCount) noexcept {
    if (auto sized = lengths.TryResize(jointCount); !sized) {
        return sized;
    }

    // 관절이 셋이면 바로 풀므로 길이만 쓴다.
    const usize reachCount = jointCount > TwoBoneJoints ? jointCount : 0;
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
    ROCKS_ASSERT(joints.Size() >= TwoBoneJoints && scratch.lengths.Size() >= joints.Size());
    const bool isTwoBone = joints.Size() == TwoBoneJoints;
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
