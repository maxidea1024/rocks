#include "SkeletonSocketMotion.h"

#include "../Sockets/SocketPose.h"
#include "BoneOffsetMath.h"

namespace rocks::editor {

namespace skeleton_socket_motion_file {

namespace {

double Unscaled(double value, double scale) noexcept {
    return scale != 0.0 ? value / scale : 0.0;
}

// 메시 공간의 이동을 joint의 공간에서 본 것이다.
Vec3d MoveInJoint(const Vec3d& move, const Transform& joint) noexcept {
    const Vec3d local = Quatd(joint.rotation).Conjugate().RotateVector(move);
    return Vec3d(Unscaled(local.x, joint.scale.x), Unscaled(local.y, joint.scale.y),
                 Unscaled(local.z, joint.scale.z));
}

// 메시 공간의 turn을 joint의 공간에서 본 회전이다.
Quatd TurnInJoint(const Quatd& turn, const Transform& joint) noexcept {
    const Quatd rotation(joint.rotation);
    return MirrorTurn(rotation.Conjugate() * turn * rotation, joint.scale);
}

Vec3d Multiply(const Vec3d& a, const Vec3d& b) noexcept {
    return Vec3d(a.x * b.x, a.y * b.y, a.z * b.z);
}

} // namespace

} // namespace skeleton_socket_motion_file

using namespace skeleton_socket_motion_file;

BoneSocket MoveBoneSocket(const BoneSocket& start, const Transform& joint,
                          const EditorViewportGizmoDelta& delta) noexcept {
    BoneSocket moved = start;
    moved.relativeLocation = start.relativeLocation + MoveInJoint(delta.translation, joint);
    if (delta.rotation != Quatd::Identity()) {
        // 쓸 수 없는 회전이면 그대로 둔다.
        moved.relativeRotation =
            TurnSocket({.rotation = start.relativeRotation}, TurnInJoint(delta.rotation, joint))
                .ValueOr(start.relativeRotation);
    }

    moved.relativeScale = Multiply(start.relativeScale, delta.scale);
    return moved;
}

Transform MoveBoneOffset(const Transform& start, const Transform& base,
                         const EditorViewportGizmoDelta& delta) noexcept {
    Transform moved = start;
    moved.translation = start.translation + MoveInJoint(delta.translation, base);
    if (delta.rotation != Quatd::Identity()) {
        // 쓸 수 없는 회전이면 그대로 둔다.
        const auto turned = (TurnInJoint(delta.rotation, base) * start.rotation).TryNormalize();
        moved.rotation = turned ? turned.Value() : start.rotation;
    }

    moved.scale = Multiply(start.scale, delta.scale);
    return moved;
}

} // namespace rocks::editor
