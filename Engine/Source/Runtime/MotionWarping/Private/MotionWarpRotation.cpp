#include "MotionWarpPiece.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/MatrixFactory.h>
#include <Core/Math/Rotator.h>

// 방향을 목표에 맞춘다(Docs/Design/MotionWarping 3.4절).
namespace rocks {

namespace motion_warp_rotation {

// 목표까지의 수평 거리가 이보다 짧으면 바라볼 방향을 새로 구하지 않는다(cm).
constexpr double MinFacingDistance = 1.0;
// 이보다 작게 도는 축에는 배율을 곱하지 않는다(도).
constexpr double MinScaledAngle = 1.0e-3;

// up을 위로 두고 forward를 앞으로 보는 회전이다. forward는 up과 직각인 단위 벡터다.
Quatd LookAlong(const Vec3d& forward, const Vec3d& up) noexcept {
    const Vec3d right = Cross(up, forward);
    const Mat4d axes = Mat4d::FromRows(Vec4d(forward, 0.0), Vec4d(right, 0.0), Vec4d(up, 0.0),
                                       Vec4d(0.0, 0.0, 0.0, 1.0));
    const auto rotation = Quatd::TryFromRotationMatrix(axes);
    return rotation ? rotation.Value() : Quatd::Identity();
}

// 목표를 바라보는 Actor의 방향이다. 목표에 거의 닿았으면 마지막 방향을, 그것도 없으면 지금 방향을
// 쓴다.
Quatd Facing(MotionWarpWindowState& state, const MotionWarpGoal& goal,
             const MotionWarpFrame& frame) noexcept {
    const Vec3d toGoal = frame.WithoutHeight(goal.location - frame.ActorLocation());
    if (const double distance = toGoal.Length(); distance >= MinFacingDistance) {
        state.facing = LookAlong(toGoal * (1.0 / distance), frame.Up());
        state.hasFacing = true;
    }

    return state.hasFacing ? state.facing : frame.ActorRotation();
}

double ScaledAngle(double moved, double remaining, double target, double limit) noexcept {
    double angle = moved;
    if (math::Abs(remaining) >= MinScaledAngle) {
        const double wanted = remaining + Rotator<double>::NormalizeAxis(target - remaining);
        angle = moved * (wanted / remaining);
    }

    return limit > 0.0 ? math::Clamp(angle, -limit, limit) : angle;
}

Rotator<double> ToRotator(const Quatd& rotation) noexcept {
    const auto rotator = Rotator<double>::TryFromQuaternion(rotation);
    return rotator ? rotator.Value() : Rotator<double>();
}

} // namespace motion_warp_rotation

float MotionWarpRotationDeadline(const MotionWarpStep& step) noexcept {
    const float startedAt = step.state.startedAt;
    const float ratio = step.window.warp->rotationTimeRatio;
    return ratio >= 1.0f ? step.window.end : startedAt + (step.window.end - startedAt) * ratio;
}

Quat WarpRotation(MotionWarpStep& step, const MotionWarpGoal& goal,
                  const MotionWarpPiece& piece) noexcept {
    using namespace motion_warp_rotation;
    const MotionWarpEventSettings& settings = *step.window.warp;
    const MotionWarpFrame& frame = piece.frame;
    Quatd wanted = goal.rotation;
    if (settings.rotationType == MotionWarpRotationType::Facing) {
        wanted =
            Facing(step.state, goal, frame) * frame.MeshFromActor() * goal.turnAfter.Conjugate();
    }

    wanted = settings.rotationOffset.ToQuaternion() * wanted;
    // 셋 다 지금 메시의 방향에서 잰다.
    const Quatd target = NormalizedRotation(frame.Rotation().Conjugate() * wanted);
    const Quatd remaining = NormalizedRotation(Quatd(piece.remaining.rotation));
    const Quatd moved = NormalizedRotation(Quatd(piece.motion.rotation));
    const float length = piece.end - piece.begin;
    const double limit = double{settings.maxRotationRate} * double{length};
    if (settings.rotationMethod == MotionWarpRotationMethod::Scale) {
        const Rotator<double> to = ToRotator(target);
        const Rotator<double> rest = ToRotator(remaining);
        Rotator<double> turned = ToRotator(moved);
        turned.yaw = ScaledAngle(turned.yaw, rest.yaw, to.yaw, limit);
        turned.pitch = ScaledAngle(turned.pitch, rest.pitch, to.pitch, limit);
        return Quat(turned.ToQuaternion());
    }

    // 남은 차이 가운데 이 조각에서 돌 비율이다.
    const float left = MotionWarpRotationDeadline(step) - piece.begin;
    double share = left <= length ? 1.0 : double{length} / double{left};
    if (settings.rotationMethod != MotionWarpRotationMethod::Slerp) {
        const double angle = math::RadiansToDegrees(AngularDistance(remaining, target));
        const double allowed = angle <= limit ? 1.0 : limit / angle;
        share = settings.rotationMethod == MotionWarpRotationMethod::ConstantRate
                    ? allowed
                    : math::Min(share, allowed);
    }

    const Quatd toward = Slerp(remaining, target, share);
    return Quat(NormalizedRotation(toward * remaining.Conjugate() * moved));
}

} // namespace rocks
