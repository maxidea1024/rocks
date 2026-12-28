#include "IkChainBend.h"

#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/VectorUtility.h>
#include <IkRig/CcdIk.h>
#include <IkRig/IkMath.h>

namespace rocks {

namespace {

using ik_math::RotationBetween;
using ik_math::SafeNormal;

// 이보다 작은 각은 돌리지 않는다(UE와 같다). 한 바퀴에 아무 관절도 돌지 않으면 그만 푼다.
constexpr double MinimumTurn = 1.0e-4;

struct CcdTurn {
    Vec3d axis;
    double angle = 0.0;
};

// 관절이 turn만큼 돌려고 할 때 돌 수 있는 각이다.
CcdTurn LimitTurn(const CcdIkJoint& joint, usize index, const Quatd& turn,
                  const CcdIkOptions& options, Span<const double> turnLimits) noexcept {
    CcdTurn limited;
    turn.ToAxisAngle(limited.axis, limited.angle);
    limited.angle = math::Min(limited.angle, math::Max(options.stepLimit, 0.0));
    if (!turnLimits.IsEmpty()) {
        limited.angle = math::Min(limited.angle, math::Max(turnLimits[index] - joint.turned, 0.0));
    }

    return limited;
}

// 관절 하나를 돌려 끝이 목표 쪽을 보게 한다. 돌았으면 참이다.
bool TurnCcdJoint(Span<CcdIkJoint> joints, usize index, const Vec3d& goal,
                  const CcdIkOptions& options, Span<const double> turnLimits) noexcept {
    CcdIkJoint& joint = joints[index];
    const Vec3d pivot = joint.position;
    const CcdTurn turn =
        LimitTurn(joint, index, RotationBetween(joints.Last().position - pivot, goal - pivot),
                  options, turnLimits);
    if (turn.angle <= MinimumTurn) {
        return false;
    }

    const Quatd rotation = Quatd::FromUnitAxisAngle(turn.axis, turn.angle);
    joint.turned += turn.angle;
    joint.rotation = ik_math::Renormalize(rotation * joint.rotation);
    for (usize child = index + 1; child < joints.Size(); ++child) {
        joints[child].position = pivot + rotation.RotateVector(joints[child].position - pivot);
        joints[child].rotation = ik_math::Renormalize(rotation * joints[child].rotation);
    }

    return true;
}

// 사슬의 선에서 가장 멀리 벗어난 관절까지의 거리다. direction은 그 선이다(단위).
double FarthestOffset(Span<const CcdIkJoint> joints, const Vec3d& direction,
                      Vec3d& farthest) noexcept {
    double distance = 0.0;
    for (const CcdIkJoint& joint : joints) {
        const Vec3d offset = joint.position - joints[0].position;
        const Vec3d away = offset - ProjectOntoUnit(offset, direction);
        if (away.Length() > distance) {
            farthest = away;
            distance = away.Length();
        }
    }

    return distance;
}

// 거의 곧은 사슬을 관절을 돌려서 조금 굽힌다. 곧은 사슬에서는 어느 관절을 돌려도 줄 밖으로 나가지
// 못한다.
void BendCcdChain(Span<CcdIkJoint> joints, double length, const CcdIkOptions& options,
                  Span<const double> turnLimits) noexcept {
    const Vec3d direction = SafeNormal(joints.Last().position - joints[0].position);
    if (joints.Size() < 3 || direction == Vec3d::Zero()) {
        return;
    }

    Vec3d farthest;
    const double offset = FarthestOffset(joints, direction, farthest);
    const Vec3d bend = offset >= ik_detail::MinimumBendOffset
                           ? farthest / offset
                           : ik_detail::StraightLimbBend(direction, joints[0].rotation);
    Quatd carried;
    Vec3d original = joints[0].position;
    double pushed = 0.0;
    for (usize index = 0; index + 1 < joints.Size(); ++index) {
        // 관절마다 밀 거리의 차이만큼 마디를 기울인다.
        const Vec3d segment = joints[index + 1].position - original;
        const double next = ik_detail::StraightChainPush(index + 1, joints.Size(), offset, length);
        const Quatd wanted = RotationBetween(segment, segment + bend * (next - pushed));
        const CcdTurn turn =
            LimitTurn(joints[index], index, wanted * carried.Conjugate(), options, turnLimits);
        carried = Quatd::FromUnitAxisAngle(turn.axis, turn.angle) * carried;
        joints[index].turned += turn.angle;
        joints[index].rotation = ik_math::Renormalize(carried * joints[index].rotation);
        original = joints[index + 1].position;
        pushed = next;
        joints[index + 1].position = joints[index].position + carried.RotateVector(segment);
    }

    joints.Last().rotation = ik_math::Renormalize(carried * joints.Last().rotation);
}

} // namespace

double SolveCcdIk(Span<CcdIkJoint> joints, const Vec3d& goal, const CcdIkOptions& options,
                  Span<const double> turnLimits) noexcept {
    ROCKS_ASSERT(joints.Size() >= 2 &&
                 (turnLimits.IsEmpty() || turnLimits.Size() == joints.Size()));
    double missed = Distance(joints.Last().position, goal);
    if (missed <= options.precision) {
        return missed;
    }

    double length = 0.0;
    for (usize joint = 1; joint < joints.Size(); ++joint) {
        length += Distance(joints[joint].position, joints[joint - 1].position);
    }

    if (Distance(goal, joints[0].position) < length) {
        BendCcdChain(joints, length, options, turnLimits);
    }

    const usize count = joints.Size() - 1;
    const int32 iterations = math::Max(options.maxIterations, 1);
    for (int32 iteration = 0; iteration < iterations && missed > options.precision; ++iteration) {
        bool isTurned = false;
        for (usize step = 0; step < count; ++step) {
            const usize index = options.startsFromTail ? count - 1 - step : step;
            isTurned = TurnCcdJoint(joints, index, goal, options, turnLimits) || isTurned;
        }

        missed = Distance(joints.Last().position, goal);
        if (!isTurned) {
            break;
        }
    }

    return missed;
}

} // namespace rocks
