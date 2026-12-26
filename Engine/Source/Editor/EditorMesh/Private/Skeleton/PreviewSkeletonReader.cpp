#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PreviewSkeletonReader.h"

#include "../Preview/MeshPreview.h"
#include "SkeletonPose.h"
#include "SkinnedBoneNames.h"

#include <AnimationRuntime/PoseSkeleton.h>
#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkinnedMeshShared.h>

namespace rocks::editor {

Result<void> PreviewSkeletonReader::Read(SkeletonPose& pose) const noexcept {
    auto read = preview_.VisitSkeletalMesh(MeshPreview::SkeletalMeshVisitor::CreateLambda(
        [this, &pose](const SkeletalMeshComponent& component) noexcept {
            return ReadFrom(component, pose);
        }));
    if (read) {
        return read;
    }

    pose.Clear();
    // 로드 전이다.
    return read.Error() == ErrorCode::NotReady ? Result<void>::Success() : Move(read);
}

Result<void> PreviewSkeletonReader::ReadFrom(const SkeletalMeshComponent& component,
                                             SkeletonPose& pose) const noexcept {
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
        const auto name = FindSkinnedBoneName(mesh, bone, names_);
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

Result<void> PreviewSkeletonReader::ReadPlaces(const SkeletalMeshComponent& component,
                                               SkeletonPose& pose) noexcept {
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

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
