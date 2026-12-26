#include "MotionWarpFrame.h"

namespace rocks {

namespace motion_warp_frame {

constexpr double Reciprocal(double value) noexcept {
    return value == 0.0 ? 0.0 : 1.0 / value;
}

} // namespace motion_warp_frame

Quatd NormalizedRotation(const Quatd& rotation) noexcept {
    const auto unit = rotation.TryNormalize();
    return unit ? unit.Value() : Quatd::Identity();
}

MotionWarpFrame::MotionWarpFrame(const MotionWarpInput& input) noexcept : up_(input.up) {
    using motion_warp_frame::Reciprocal;
    const Transform3d component = input.component.ToTransform3d();
    const Transform3d actor = input.actor.ToTransform3d();
    location_ = component.translation;
    rotation_ = NormalizedRotation(component.rotation);
    scale_ = component.scale;
    inverseScale_ = Vec3d(Reciprocal(scale_.x), Reciprocal(scale_.y), Reciprocal(scale_.z));
    meshFromActor_ = NormalizedRotation(NormalizedRotation(actor.rotation).Conjugate() * rotation_);
    actorOffset_ = rotation_.UnrotateVector(actor.translation - location_);
}

void MotionWarpFrame::Advance(const Transform3f& piece) noexcept {
    moved_ = moved_ + turned_.RotateVector(Vec3d(piece.translation));
    turned_ = NormalizedRotation(turned_ * Quatd(piece.rotation));
}

} // namespace rocks
