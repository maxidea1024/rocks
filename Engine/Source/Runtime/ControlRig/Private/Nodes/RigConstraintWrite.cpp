#include "RigConstraintWrite.h"

#include "RigElementAccess.h"
#include "RigElementWriter.h"

#include <ControlRig/RigAngles.h>
#include <ControlRig/RigTransformMath.h>

namespace rocks::rig_nodes {

namespace {

Vec3d PickAxes(const RigFollowedAxes& axes, const Vec3d& target, const Vec3d& current) noexcept {
    return Vec3d(axes.x ? target.x : current.x, axes.y ? target.y : current.y,
                 axes.z ? target.z : current.z);
}

Quatd PickRotation(const RigFollowedAxes& axes, RigRotationOrder order, const Quatd& target,
                   const Quatd& current) noexcept {
    if (axes.HasAll()) {
        return target;
    }

    if (axes.IsEmpty()) {
        return current;
    }

    // 한 회전을 내는 각도는 둘이다. 지금 각도에 가까운 쪽을 골라야 축 하나를 끌 때 반 바퀴 돌지
    // 않는다.
    const Rotator<double> now = RigAnglesFromRotation(current, order, Rotator<double>());
    Rotator<double> angles = RigAnglesFromRotation(target, order, now);
    angles.roll = axes.x ? angles.roll : now.roll;
    angles.pitch = axes.y ? angles.pitch : now.pitch;
    angles.yaw = axes.z ? angles.yaw : now.yaw;
    return RigRotationFromAngles(angles, order);
}

} // namespace

void WriteConstrained(RigExecutionContext& context, uint32 child,
                      const RigConstraintWrite& write) noexcept {
    const RigHierarchy& hierarchy = context.Hierarchy();
    const Transform3d current = hierarchy.PlacedLocal(child);
    Transform3d target = write.target;
    if (!NormalizeTarget(context, child, target)) {
        return;
    }

    target.translation = PickAxes(write.translation, target.translation, current.translation);
    target.rotation =
        PickRotation(write.rotation, write.rotationOrder, target.rotation, current.rotation);
    target.scale = PickAxes(write.scale, target.scale, current.scale);
    target = BlendTransforms(current, target, write.weight);
    if (hierarchy.Kind(child) == RigElementKind::Control) {
        // 컨트롤의 local은 오프셋을 뺀 값이다.
        target = RemoveRigTransform(target, hierarchy.ControlOffset(child),
                                    hierarchy.Transform(child, RigSpace::Local));
    }

    const RigElementWriter writer(context, RigSpace::Local, RigPoseKind::Current, write.children);
    writer.WriteBlended(child, target, 1.0);
}

} // namespace rocks::rig_nodes
