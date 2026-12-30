#include "ControlRigMeshPose.h"

#include "ControlRigElementValue.h"

#include <AnimationRuntime/PoseSkeleton.h>
#include <ControlRig/RigTransformMath.h>
#include <Core/Assert.h>

namespace rocks::detail {

namespace control_rig_mesh_pose {

Transform3d Below(const PoseSkeleton& bones, uint32 bone, const Transform3d& local,
                  Span<const Transform3d> places) noexcept {
    const int32 parent = bones.ParentIndex(bone);
    return parent < 0 ? local : PlaceRigTransform(local, places[parent]);
}

} // namespace control_rig_mesh_pose

void ReadMeshPlaces(const PoseSkeleton& bones, Span<const Transform3f> component,
                    Span<const uint16> evaluated, Span<Transform3d> out) noexcept {
    ROCKS_ASSERT(component.Size() == bones.BoneCount() && out.Size() == bones.BoneCount());
    const Span<const Transform3f> reference = bones.ReferenceLocal();
    usize next = 0;
    for (uint32 bone = 0; bone < bones.BoneCount(); ++bone) {
        const bool hasPlace =
            evaluated.IsEmpty() || (next < evaluated.Size() && evaluated[next] == bone);
        next += hasPlace ? 1 : 0;
        out[bone] = hasPlace ? component[bone].ToTransform3d()
                             : control_rig_mesh_pose::Below(bones, bone,
                                                            reference[bone].ToTransform3d(), out);
    }
}

void BuildMeshPose(const PoseSkeleton& bones, Span<ControlRigPosedBone> posed,
                   Span<Transform3d> places, Span<Transform3f> local) noexcept {
    ROCKS_ASSERT(places.Size() == bones.BoneCount() && local.Size() == bones.BoneCount());
    const Span<const Transform3f> reference = bones.ReferenceLocal();
    usize next = 0;
    for (uint32 bone = 0; bone < bones.BoneCount(); ++bone) {
        local[bone] = reference[bone];
        if (next < posed.Size() && posed[next].bone == bone) {
            ControlRigPosedBone& target = posed[next];
            ++next;
            const Transform3d base = reference[bone].ToTransform3d();
            const int32 parent = bones.ParentIndex(bone);
            const Transform3d placed =
                parent < 0 ? target.place : RemoveRigTransform(target.place, places[parent], base);
            const Transform3f value =
                BlendRigTransforms(base, placed, target.weight).RoundToTransform3f();
            // float로 좁히다가 넘칠 수도 있다.
            target.isRefused = !target.place.IsValid() || !value.IsValid();
            local[bone] = target.isRefused ? local[bone] : value;
        }

        places[bone] =
            control_rig_mesh_pose::Below(bones, bone, local[bone].ToTransform3d(), places);
    }

    ROCKS_ASSERT(next == posed.Size());
}

} // namespace rocks::detail
