#pragma once

#include <Base/Types.h>
#include <ControlRig/ControlRigBones.h>
#include <ControlRig/RigHierarchy.h>
#include <ControlRig/RigPoseKind.h>

// 메시의 본과 rig의 본의 부모를 견준다(Docs/Design/ControlRig 11.5절).
namespace rocks {

// rig의 본이 따르는 부모가 메시의 본이면 그 번호다. 없으면 NoBone이다.
inline uint32 MeshParentOfRigBone(const RigHierarchy& hierarchy, uint32 element,
                                  const ControlRigBones& bones, RigPoseKind pose) noexcept {
    const uint32 parent = hierarchy.FirstParent(element, pose);
    if (parent == RigHierarchy::NoElement || hierarchy.Kind(parent) != RigElementKind::Bone) {
        return ControlRigBones::NoBone;
    }

    const uint32 bone = bones.Find(hierarchy.Key(parent).name);
    return bone < bones.PoseBoneCount() ? bone : ControlRigBones::NoBone;
}

// 부모가 같은 본이거나 둘 다 없는지다. 그러면 부모 기준의 자세를 그대로 옮겨도 자리가 같다.
inline bool HasSameParent(const RigHierarchy& hierarchy, uint32 element,
                          const ControlRigBones& bones, uint32 bone, RigPoseKind pose) noexcept {
    const int32 parent = bones.Bones()[bone].parent;
    return parent < 0 ? hierarchy.FirstParent(element, pose) == RigHierarchy::NoElement
                      : MeshParentOfRigBone(hierarchy, element, bones, pose) ==
                            static_cast<uint32>(parent);
}

} // namespace rocks
