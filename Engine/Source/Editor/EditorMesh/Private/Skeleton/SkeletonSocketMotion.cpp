#include "SkeletonSocketMotion.h"

#include "../Sockets/SocketPose.h"

namespace rocks::editor {

namespace skeleton_socket_motion_file {

namespace {

double Unscaled(double value, double scale) noexcept {
    return scale != 0.0 ? value / scale : 0.0;
}

double SignOf(double value) noexcept {
    return value < 0.0 ? -1.0 : 1.0;
}

// 메시 공간의 turn을 joint의 공간에서 본 회전이다. 거울 M을 거친 회전 M·R·M은 축이 det(M)·M만큼
// 바뀐 회전이다.
Quatd TurnInJoint(const Quatd& turn, const Transform& joint) noexcept {
    const Quatd rotation(joint.rotation);
    const Quatd local = rotation.Conjugate() * turn * rotation;
    const Vec3d signs(SignOf(joint.scale.x), SignOf(joint.scale.y), SignOf(joint.scale.z));
    const double mirror = signs.x * signs.y * signs.z;
    return Quatd(local.x * mirror * signs.x, local.y * mirror * signs.y, local.z * mirror * signs.z,
                 local.w);
}

} // namespace

} // namespace skeleton_socket_motion_file

using namespace skeleton_socket_motion_file;

BoneSocket MoveBoneSocket(const BoneSocket& start, const Transform& joint,
                          const EditorViewportGizmoDelta& delta) noexcept {
    BoneSocket moved = start;
    const Vec3d offset = Quatd(joint.rotation).Conjugate().RotateVector(delta.translation);
    moved.relativeLocation = start.relativeLocation + Vec3d(Unscaled(offset.x, joint.scale.x),
                                                            Unscaled(offset.y, joint.scale.y),
                                                            Unscaled(offset.z, joint.scale.z));
    if (delta.rotation != Quatd::Identity()) {
        // 쓸 수 없는 회전이면 그대로 둔다.
        moved.relativeRotation =
            TurnSocket({.rotation = start.relativeRotation}, TurnInJoint(delta.rotation, joint))
                .ValueOr(start.relativeRotation);
    }

    moved.relativeScale =
        Vec3d(start.relativeScale.x * delta.scale.x, start.relativeScale.y * delta.scale.y,
              start.relativeScale.z * delta.scale.z);
    return moved;
}

} // namespace rocks::editor
