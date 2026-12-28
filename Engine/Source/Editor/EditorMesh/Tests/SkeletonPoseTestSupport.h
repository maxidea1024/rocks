#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Skeleton/SkeletonPose.h"

#include <Core/Containers/Array.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/Allocator.h>
#include <Core/Move.h>
#include <Core/Text/Name.h>

// 스켈레톤 viewport 시험이 함께 쓰는 자세다(Docs/Design/MeshEditor 17.5절).
namespace rocks::skeleton_pose_test {

// 관절 하나다.
struct JointSpec {
    Name name{};
    int32 parent = NoParentBone;
    Vec3 place{};
    // 메시 공간의 회전이다.
    Quat rotation{};
    bool evaluated = true;
    bool isVirtual = false;
};

// specs의 관절을 pose에 넣는다. 배율은 1이다.
inline bool FillPose(Span<const JointSpec> specs, editor::SkeletonPoseKey key,
                     editor::SkeletonPose& pose) noexcept {
    Allocator& allocator = pose.GetAllocator();
    Array<editor::SkeletonJoint> joints(allocator);
    Array<Transform3f> places(allocator);
    for (const JointSpec& spec : specs) {
        const auto kind =
            spec.isVirtual ? editor::SkeletonItemKind::VirtualBone : editor::SkeletonItemKind::Bone;
        if (!joints.TryPushBack({.ref = {.kind = kind, .name = spec.name},
                                 .parent = spec.parent,
                                 .evaluated = spec.evaluated}) ||
            !places.TryPushBack(Transform3f(spec.rotation, spec.place, Vec3::One()))) {
            return false;
        }
    }

    return pose.SetJoints(key, Move(joints)).IsOk() && pose.SetTransforms(places.View()).IsOk();
}

} // namespace rocks::skeleton_pose_test

#endif // ROCKS_WITH_EDITOR_DATA
