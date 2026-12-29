#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <AnimationRuntime/PoseSkeleton.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <SkeletonView/SkeletonPose.h>
#include <SkeletonView/SkeletonPoseReading.h>
#include <SkeletonView/SkinnedBoneNames.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkinnedMeshShared.h>

namespace rocks::editor {

namespace skeleton_pose_reading_file {

namespace {

// 자세를 더한 본의 기준 자리까지 읽는다. pose에는 component의 관절이 이미 있다.
Result<void> ReadPlaces(const SkeletalMeshComponent& component, SkeletonPose& pose) noexcept {
    if (auto set = pose.SetTransforms(component.ComponentSpaceTransforms()); !set) {
        return set;
    }

    const PoseSkeleton& bones = component.LoadedSkinnedMesh()->bones;
    for (const PreviewBoneOffset& offset : component.PreviewBoneOffsets()) {
        const int32 bone = bones.FindBone(offset.bone);
        const Optional<Transform> base = component.FindPreviewBoneBase(offset.bone);
        if (bone >= 0 && base.HasValue()) {
            pose.SetBase(static_cast<uint32>(bone), base.Value());
        }
    }

    return Result<void>::Success();
}

} // namespace

} // namespace skeleton_pose_reading_file

using namespace skeleton_pose_reading_file;

Result<void> ReadSkeletonPose(const SkeletalMeshComponent& component, NamePool& names,
                              SkeletonPose& pose) noexcept {
    const SkinnedMeshShared& mesh = *component.LoadedSkinnedMesh();
    const int32 lod = component.RenderLod();
    const Span<const Transform3f> transforms = component.ComponentSpaceTransforms();
    if (lod < 0 || static_cast<usize>(lod) >= mesh.lods.Size() ||
        transforms.Size() != mesh.bones.BoneCount()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const SkeletonPoseKey key{.generation = mesh.generation, .lod = static_cast<uint32>(lod)};
    if (pose.Key() == Optional<SkeletonPoseKey>(key)) {
        return ReadPlaces(component, pose);
    }

    const uint32 count = mesh.bones.BoneCount();
    Array<SkeletonJoint> joints(pose.GetAllocator());
    if (auto reserved = joints.TryReserve(count); !reserved) {
        return reserved;
    }

    for (uint32 bone = 0; bone < count; ++bone) {
        const auto name = FindSkinnedBoneName(mesh, bone, names);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        const bool isVirtual = bone >= mesh.bones.RawBoneCount();
        (void)joints.TryPushBack(
            {.ref = {.kind = isVirtual ? SkeletonItemKind::VirtualBone : SkeletonItemKind::Bone,
                     .name = name.Value()},
             .parent = mesh.bones.ParentIndex(bone),
             .evaluated = isVirtual});
    }

    for (const uint16 bone : mesh.lods[key.lod].requiredBones) {
        if (bone < count) {
            joints[bone].evaluated = true;
        }
    }

    auto set = pose.SetJoints(key, Move(joints));
    if (set) {
        set = pose.SetReferences(mesh.bones.ReferenceLocal());
    }

    return set ? ReadPlaces(component, pose) : Move(set);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
