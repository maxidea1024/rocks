#include "ControlRigElementValue.h"

#include <ControlRig/RigElementKind.h>
#include <ControlRig/RigHierarchy.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>

namespace rocks::detail {

ControlRigElementValue ReadRigElement(const RigHierarchy& rig, uint32 element) noexcept {
    ControlRigElementValue value;
    if (rig.Kind(element) == RigElementKind::Control) {
        value.control = rig.ControlValue(element);
    } else {
        value.local = rig.Transform(element, RigSpace::Local);
    }

    return value;
}

void WriteRigElement(RigHierarchy& rig, uint32 element,
                     const ControlRigElementValue& value) noexcept {
    // 읽은 값이라 유한하다.
    if (rig.Kind(element) == RigElementKind::Control) {
        (void)rig.SetControlValue(element, value.control);
    } else {
        (void)rig.SetTransform(element, value.local, RigSpace::Local);
    }
}

Transform3d BlendRigTransforms(const Transform3d& base, const Transform3d& target,
                               float weight) noexcept {
    if (weight >= 1.0f) {
        return target;
    }

    const double ratio = weight;
    return Transform3d(Slerp(base.rotation, target.rotation, ratio),
                       base.translation + (target.translation - base.translation) * ratio,
                       base.scale + (target.scale - base.scale) * ratio);
}

float RigLinkWeight(float weight) noexcept {
    return weight > 0.0f ? math::Min(weight, 1.0f) : 0.0f;
}

bool MoveRigElement(RigHierarchy& rig, uint32 element, const RigElementMove& move) noexcept {
    const Transform3d base = rig.Transform(element, RigSpace::Local, move.pose);
    if (!rig.SetTransform(element, move.target, move.space, move.pose, move.children)) {
        return false;
    }

    if (move.weight < 1.0f) {
        const Transform3d target = rig.Transform(element, RigSpace::Local, move.pose);
        (void)rig.SetTransform(element, BlendRigTransforms(base, target, move.weight),
                               RigSpace::Local, move.pose, move.children);
    }

    return true;
}

} // namespace rocks::detail
