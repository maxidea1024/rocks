#include "MotionWarpFrame.h"

#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>

namespace rocks {

namespace motion_warp_frame {

// 높이의 방향이 단위 벡터인지 볼 때의 허용 오차다(길이의 제곱).
constexpr double UnitTolerance = 1.0e-3;

// 앞 방향의 수평 성분이 이보다 짧으면 바로 위를 본다고 한다(길이의 제곱).
constexpr double MinForwardSquared = 1.0e-8;

constexpr double Reciprocal(double value) noexcept {
    return value == 0.0 ? 0.0 : 1.0 / value;
}

} // namespace motion_warp_frame

Quatd NormalizedRotation(const Quatd& rotation) noexcept {
    const auto unit = rotation.TryNormalize();
    return unit ? unit.Value() : Quatd::Identity();
}

MotionWarpFrame::MotionWarpFrame(const MotionWarpInput& input) noexcept
    : up_(input.up), appliesHeight_(input.appliesHeight) {
    using motion_warp_frame::Reciprocal;
    ROCKS_ASSERT(math::Abs(up_.LengthSquared() - 1.0) <= motion_warp_frame::UnitTolerance);
    const Transform3d component = input.component.ToTransform3d();
    const Transform3d actor = input.actor.ToTransform3d();
    ROCKS_ASSERT(component.translation.IsFinite() && component.rotation.IsFinite() &&
                 component.scale.IsFinite());
    ROCKS_ASSERT(actor.translation.IsFinite() && actor.rotation.IsFinite());
    location_ = component.translation;
    rotation_ = NormalizedRotation(component.rotation);
    scale_ = component.scale;
    inverseScale_ = Vec3d(Reciprocal(scale_.x), Reciprocal(scale_.y), Reciprocal(scale_.z));
    meshFromActor_ = NormalizedRotation(NormalizedRotation(actor.rotation).Conjugate() * rotation_);
    actorOffset_ = rotation_.UnrotateVector(actor.translation - location_);
}

void MotionWarpFrame::StartTurnedToward(double radians) noexcept {
    turned_ = WithTurn(-radians);
    turnedToward_ = radians;
}

void MotionWarpFrame::KeepTurnedToward() noexcept {
    turned_ = WithTurn(turnedToward_);
    turnedToward_ = 0.0;
}

Quatd MotionWarpFrame::WithTurn(double radians) const noexcept {
    return radians == 0.0
               ? turned_
               : NormalizedRotation(rotation_.Conjugate() * Quatd::FromUnitAxisAngle(up_, radians) *
                                    rotation_ * turned_);
}

Vec3d MotionWarpFrame::HorizontalForward(const Quatd& rotation) const noexcept {
    Vec3d forward = WithoutHeight(rotation.RotateVector(Vec3d(1.0, 0.0, 0.0)));
    if (forward.LengthSquared() < motion_warp_frame::MinForwardSquared) {
        forward = Cross(rotation.RotateVector(Vec3d(0.0, 1.0, 0.0)), up_);
    }

    return forward * (1.0 / forward.Length());
}

void MotionWarpFrame::AdvanceWithBody(const Transform3f& piece) noexcept {
    moved_ = moved_ + WithTurn(turnedToward_).RotateVector(Vec3d(piece.translation));
    turned_ = NormalizedRotation(turned_ * Quatd(piece.rotation));
}

void MotionWarpFrame::Advance(const Transform3f& piece) noexcept {
    moved_ = moved_ + turned_.RotateVector(Vec3d(piece.translation));
    turned_ = NormalizedRotation(turned_ * Quatd(piece.rotation));
}

} // namespace rocks
