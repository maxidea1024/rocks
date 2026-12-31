#include "SkeletalMeshAttributeMotion.h"

#include <Core/Assert.h>
#include <Core/Math/Quaternion.h>

namespace rocks {

void SkeletalMeshAttributeMotion::AddTime(double seconds) noexcept {
    if (seconds <= 0.0) {
        return;
    }

    const bool isSkipped = pendingSeconds_ > 0.0;
    pendingSeconds_ += seconds;
    // Control Rig 노드도 이렇게 끊는다. 이동량은 마지막 갱신의 것이다.
    if (isSkipped && pendingSeconds_ > MaxPendingSeconds) {
        pendingSeconds_ = seconds;
    }
}

void SkeletalMeshAttributeMotion::TakePose(const Transform3f* delta) noexcept {
    if (pendingSeconds_ <= 0.0) {
        return;
    }

    if (delta == nullptr) {
        Stop();
        return;
    }

    ROCKS_ASSERT(delta->translation.IsFinite() && delta->rotation.IsFinite());
    waiting_.Accumulate(*delta);
    const Transform3d moved = delta->ToTransform3d();
    Vec3d axis;
    double radians = 0.0;
    moved.rotation.ToAxisAngle(axis, radians);
    velocity_ = moved.translation / pendingSeconds_;
    turnRate_ = axis * (radians / pendingSeconds_);
    pendingSeconds_ = 0.0;
    isMoving_ = true;
    isFresh_ = true;
}

Transform3f SkeletalMeshAttributeMotion::Advance(AttributeRootMotion mode,
                                                 double seconds) noexcept {
    ROCKS_ASSERT(isMoving_ && mode != AttributeRootMotion::Off);
    silentSeconds_ = isFresh_ ? 0.0 : silentSeconds_ + seconds;
    isFresh_ = false;
    Transform3f moved = waiting_.Transform();
    waiting_.Reset();
    if (mode == AttributeRootMotion::Velocity) {
        const auto turned = Quatd::TryFromAxisAngle(turnRate_, turnRate_.Length() * seconds);
        moved.translation = Vec3(velocity_ * seconds);
        moved.rotation = turned ? Quat(turned.Value()) : Quat::Identity();
    }

    // 진행하면서 센 시간은 이어서 오는 자세가 쓰므로 남긴다.
    if (silentSeconds_ > MaxPendingSeconds) {
        isMoving_ = false;
    }

    return moved;
}

void SkeletalMeshAttributeMotion::Stop() noexcept {
    waiting_.Reset();
    pendingSeconds_ = 0.0;
    isMoving_ = false;
    isFresh_ = false;
}

} // namespace rocks
