#include "MotionWarpPiece.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/MatrixFactory.h>

// 구간의 끝에서 메시가 있어야 할 자리와 방향을 구한다(Docs/Design/MotionWarping 2.3절, 3.4절).
namespace rocks {

namespace motion_warp_goal {

// 갈 거리가 이보다 짧으면 바라볼 방향을 새로 구하지 않는다(cm).
constexpr double MinFacingDistance = 1.0;

// 구간이 끝난 뒤 남은 움직임이다(2.3절의 M). 이동 배율을 곱한 값이다.
Transform3f MotionAfterWindow(const MotionWarpStep& step, const MotionWarpInput& input) noexcept {
    const float end = step.window.end;
    if (!step.window.warp->arriveAtAnimationEnd || input.animation.MotionEnd() <= end) {
        return Transform3f::Identity();
    }

    Transform3f after = input.animation.ExtractMotion(end, input.animation.MotionEnd());
    after.translation = after.translation * static_cast<float>(input.translationScale);
    return after;
}

// up을 위로 두고 forward를 앞으로 보는 회전이다. forward는 up과 직각인 단위 벡터다.
Quatd LookAlong(const Vec3d& forward, const Vec3d& up) noexcept {
    const Vec3d right = Cross(up, forward);
    const Mat4d axes = Mat4d::FromRows(Vec4d(forward, 0.0), Vec4d(right, 0.0), Vec4d(up, 0.0),
                                       Vec4d(0.0, 0.0, 0.0, 1.0));
    const auto rotation = Quatd::TryFromRotationMatrix(axes);
    return rotation ? rotation.Value() : Quatd::Identity();
}

// rotation인 Actor를 up이 위가 되게 세운다. 앞으로 보는 수평 방향은 그대로다.
Quatd Upright(const Quatd& rotation, const MotionWarpFrame& frame) noexcept {
    return LookAlong(frame.HorizontalForward(rotation), frame.Up());
}

// 다 마쳤을 때 메시가 있을 자리를 지금 자리에서 바라보는 Actor의 방향이다. 기준점이 옆으로 떨어져
// 있으면 그 자리가 방향을 따라 돌므로, 둘이 맞는 방향을 푼다. 구할 수 없으면 false다.
bool TryFindFacing(const MotionWarpStep& step, const MotionWarpFrame& frame, const Quatd& offset,
                   Quatd& facing) noexcept {
    const Vec3d toTarget = frame.WithoutHeight(step.target.location - frame.Location());
    const double distance = toTarget.Length();
    if (distance < MinFacingDistance) {
        return false;
    }

    const Vec3d forward = toTarget * (1.0 / distance);
    const Quatd looking = LookAlong(forward, frame.Up());
    // 목표를 바로 바라볼 때, 메시의 자리에서 본 기준점이다.
    const Quatd actor =
        step.window.warp->ignoresTilt ? Upright(offset * looking, frame) : offset * looking;
    const Vec3d point =
        (actor * frame.MeshFromActor())
            .RotateVector(frame.Scale() * Vec3d(step.state.pointInRoot.translation));
    const double aside = Dot(point, Cross(frame.Up(), forward));
    if (math::Abs(aside) >= distance) {
        return false;
    }

    const double ahead = Dot(point, forward);
    if (math::Sqrt(distance * distance - aside * aside) - ahead < MinFacingDistance) {
        return false;
    }

    facing = Quatd::FromUnitAxisAngle(frame.Up(), -math::Asin(aside / distance)) * looking;
    return true;
}

} // namespace motion_warp_goal

Quatd FindWantedRotation(MotionWarpStep& step, const MotionWarpInput& input,
                         const MotionWarpFrame& frame) noexcept {
    const MotionWarpEventSettings& settings = *step.window.warp;
    const Quatd offset = settings.rotationOffset.ToQuaternion();
    Quatd arrived;
    if (settings.rotationType == MotionWarpRotationType::Facing) {
        MotionWarpWindowState& state = step.state;
        if (motion_warp_goal::TryFindFacing(step, frame, offset, state.facing)) {
            state.hasFacing = true;
        } else if (!state.hasFacing) {
            // 구할 수 없으면 처음 보던 쪽에 머문다.
            state.facing = NormalizedRotation(offset.Conjugate() * frame.ActorRotation());
            state.hasFacing = true;
        }

        arrived = offset * state.facing * frame.MeshFromActor();
    } else {
        arrived = offset * step.target.rotation * frame.MeshFromActor() *
                  Quatd(step.state.pointInRoot.rotation).Conjugate();
    }

    if (settings.ignoresTilt) {
        arrived = motion_warp_goal::Upright(arrived * frame.MeshFromActor().Conjugate(), frame) *
                  frame.MeshFromActor();
    }

    const Transform3f after = motion_warp_goal::MotionAfterWindow(step, input);
    return NormalizedRotation(arrived * Quatd(after.rotation).Conjugate());
}

MotionWarpGoal FindMotionWarpGoal(const MotionWarpStep& step, const MotionWarpInput& input,
                                  const MotionWarpFrame& frame, const Quat& turn) noexcept {
    const Transform3f after = motion_warp_goal::MotionAfterWindow(step, input);
    MotionWarpGoal goal;
    goal.rotation = NormalizedRotation(frame.Rotation() * Quatd(turn));
    // 남은 움직임까지 마쳤을 때의 방향과 자리다.
    const Quatd arrived = NormalizedRotation(goal.rotation * Quatd(after.rotation));
    goal.location = step.target.location -
                    arrived.RotateVector(frame.Scale() * Vec3d(step.state.pointInRoot.translation));
    if (!step.window.warp->alignFeet) {
        const double height = Dot(arrived.RotateVector(frame.ActorFromMesh()), frame.Up());
        goal.location = goal.location - frame.Up() * height;
    }

    goal.location =
        goal.location - goal.rotation.RotateVector(frame.Scale() * Vec3d(after.translation));
    return goal;
}

} // namespace rocks
