#include "MotionWarpPiece.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>

// 방향을 목표에 맞춘다(Docs/Design/MotionWarping 3.4절).
namespace rocks {

namespace motion_warp_rotation {

// 이보다 작게 도는 축에는 배율을 곱하지 않는다(도).
constexpr double MinScaledAngle = 1.0e-3;

// 남은 회전에 견준 이 조각의 비율만큼 남은 차이를 더한다. 갔다가 돌아오는 회전에서도 차이보다 크게
// 벗어나지 않는다.
double ScaledAngle(double moved, double remaining, double target, double limit) noexcept {
    double angle = moved;
    if (math::Abs(remaining) >= MinScaledAngle) {
        const double share = math::Clamp(moved / remaining, 0.0, 1.0);
        angle += share * Rotator<double>::NormalizeAxis(target - remaining);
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

Quat WarpRotation(const MotionWarpStep& step, const Quatd& wanted,
                  const MotionWarpPiece& piece) noexcept {
    using namespace motion_warp_rotation;
    const MotionWarpEventSettings& settings = *step.window.warp;
    // 셋 다 지금 메시의 방향에서 잰다.
    const Quatd target = NormalizedRotation(piece.frame.Rotation().Conjugate() * wanted);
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
