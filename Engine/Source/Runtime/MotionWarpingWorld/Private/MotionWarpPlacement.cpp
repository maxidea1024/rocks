#include "MotionWarpPlacement.h"

#include <World/Movement/RootMotionModifierContext.h>
#include <World/Movement/RootMotionMove.h>

#include <Base/InitializerList.h>

namespace rocks::detail {

void MotionWarpPlacement::Move(const Transform3f& motion,
                               const RootMotionModifierContext& context) noexcept {
    RootMotionMove move = ConvertRootMotionToWorld(component, actor, motion);
    if (!context.appliesHeight) {
        move.translation = move.translation - context.up * Dot(move.translation, context.up);
    }

    // Actor가 움직이면 붙어 있는 메시도 함께 움직인다.
    const Vec3d pivot = actor.ToTransform3d().translation;
    for (Transform* placed : {&component, &actor}) {
        const Transform3d before = placed->ToTransform3d();
        const Vec3d arm = move.rotation.RotateVector(before.translation - pivot);
        *placed = Transform(move.rotation * before.rotation, pivot + move.translation + arm,
                            before.scale);
    }
}

Vec3d MotionWarpPlacement::MeshLocation() const noexcept {
    return component.ToTransform3d().translation;
}

} // namespace rocks::detail
