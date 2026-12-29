#include <MeshTools/SkinnedMeshBones.h>

#include <Base/NumericLimits.h>

#include "SkinInfluenceRebuild.h"
#include "SkinPoseBake.h"

// LOD에서 본 빼기(Docs/Design/MeshAnimationAssets 6.8.2절, UE MeshBoneReduction.cpp
// GetBoneReductionData·FixUpSectionBoneMaps)다.
namespace rocks {

namespace {

namespace skinned_mesh_bones {

bool ValidHierarchy(const BoneHierarchy& bones, const SkinnedMeshBuildResult& mesh,
                    Span<const uint16> requiredByOthers) noexcept {
    const usize count = bones.bones.Size();
    if (count > static_cast<usize>(NumericLimits<uint16>::Max()) + 1) {
        return false;
    }

    for (usize bone = 0; bone < count; ++bone) {
        if (bones.bones[bone].parentIndex >= static_cast<int32>(bone)) {
            return false;
        }
    }

    const auto inside = [count](Span<const uint16> list) noexcept {
        for (const uint16 bone : list) {
            if (bone >= count) {
                return false;
            }
        }

        return true;
    };
    return inside(mesh.boneMap.View()) && inside(mesh.requiredBones.View()) &&
           inside(requiredByOthers);
}

bool ValidInput(const BoneHierarchy& bones, const SkinnedMeshBoneRemoval& removal,
                const SkinnedMeshBuildResult& mesh) noexcept {
    return skin_influences::ValidSkin(mesh) &&
           ValidHierarchy(bones, mesh, removal.requiredByOthers) &&
           skin_pose_bake::ValidPose(bones, mesh, removal.bakePose);
}

// 본마다 대신 쓸 본이다. 남는 본은 자기 번호다.
Result<bool> FindReplacements(const BoneHierarchy& bones, Span<const Name> bonesToRemove,
                              Array<uint16>& replacements) noexcept {
    const usize count = bones.bones.Size();
    if (auto resized = replacements.TryResize(count); !resized) {
        return Result<bool>::Failure(resized.Error());
    }

    for (usize bone = 0; bone < count; ++bone) {
        replacements[bone] = static_cast<uint16>(bone);
    }

    // 뺄 본은 먼저 부모를 적는다. 부모가 앞에 있으므로 차례로 따라가면 남은 조상이 된다.
    bool removes = false;
    for (const Name& name : bonesToRemove) {
        const int32 bone = FindBoneIndex(bones, name);
        if (bone >= 0 && bones.bones[static_cast<usize>(bone)].parentIndex != NoParentBone) {
            replacements[static_cast<usize>(bone)] =
                static_cast<uint16>(bones.bones[static_cast<usize>(bone)].parentIndex);
            removes = true;
        }
    }

    for (usize bone = 0; bone < count; ++bone) {
        const int32 parent = bones.bones[bone].parentIndex;
        if (parent == NoParentBone) {
            continue;
        }

        const uint16 ancestor = replacements[static_cast<usize>(parent)];
        if (replacements[bone] != bone || ancestor != parent) {
            replacements[bone] = ancestor;
        }
    }

    return Result<bool>::Success(removes);
}

Result<void> KeepRequired(const BoneHierarchy& bones, Span<const uint16> replacements,
                          Span<const uint16> requiredByOthers, Allocator& scratch,
                          const Array<uint16>& before, Array<uint16>& after) noexcept {
    Array<uint8> kept(scratch);
    if (auto resized = kept.TryResize(bones.bones.Size()); !resized) {
        return resized;
    }

    for (usize bone = 0; bone < kept.Size(); ++bone) {
        kept[bone] = replacements[bone] == bone ? 1 : 0;
    }

    for (const uint16 required : requiredByOthers) {
        for (int32 bone = required; bone != NoParentBone && kept[static_cast<usize>(bone)] == 0;
             bone = bones.bones[static_cast<usize>(bone)].parentIndex) {
            kept[static_cast<usize>(bone)] = 1;
        }
    }

    if (auto reserved = after.TryReserve(before.Size()); !reserved) {
        return reserved;
    }

    for (const uint16 bone : before) {
        if (kept[bone] != 0) {
            (void)after.TryPushBack(bone);
        }
    }

    return Result<void>::Success();
}

} // namespace skinned_mesh_bones

} // namespace

Result<void> RemoveSkinnedMeshBones(const BoneHierarchy& bones,
                                    const SkinnedMeshBoneRemoval& removal,
                                    SkinnedMeshBuildResult& mesh) noexcept {
    if (!skinned_mesh_bones::ValidInput(bones, removal, mesh)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = mesh.influences.GetAllocator();
    Allocator& temporary = removal.scratch != nullptr ? *removal.scratch : allocator;
    Array<uint16> replacements(temporary);
    auto removes = skinned_mesh_bones::FindReplacements(bones, removal.bonesToRemove, replacements);
    if (!removes) {
        return Result<void>::Failure(removes.Error());
    }

    if (!removes.Value()) {
        return Result<void>::Success();
    }

    // 정점은 그대로다.
    Array<uint32> sources(temporary);
    if (auto reserved = sources.TryReserve(mesh.mesh.positions.Size()); !reserved) {
        return reserved;
    }

    for (uint32 vertex = 0; vertex < mesh.mesh.VertexCount(); ++vertex) {
        (void)sources.TryPushBack(vertex);
    }

    SkinnedMeshBuildResult rebuilt(allocator);
    if (auto done =
            skin_influences::RebuildInfluences(mesh, sources.View(), replacements.View(),
                                               MeshCookedInfluencesHigh, temporary, rebuilt);
        !done) {
        return done;
    }

    if (auto kept =
            skinned_mesh_bones::KeepRequired(bones, replacements.View(), removal.requiredByOthers,
                                             temporary, mesh.requiredBones, rebuilt.requiredBones);
        !kept) {
        return kept;
    }

    // 옮기는 영향은 본을 바꾸기 전의 것이다. 실패하면 정점을 건드리지 않는다.
    if (!removal.bakePose.IsEmpty()) {
        if (auto baked = skin_pose_bake::BakeRemovedBones(bones, removal.bakePose,
                                                          replacements.View(), temporary, mesh);
            !baked) {
            return baked;
        }
    }

    mesh.influencesPerVertex = rebuilt.influencesPerVertex;
    mesh.influences = Move(rebuilt.influences);
    mesh.profiles = Move(rebuilt.profiles);
    mesh.boneMap = Move(rebuilt.boneMap);
    mesh.requiredBones = Move(rebuilt.requiredBones);
    return Result<void>::Success();
}

Result<void> BakeSkinnedMeshBones(const BoneHierarchy& bones, const SkinnedMeshBoneRemoval& removal,
                                  SkinnedMeshBuildResult& mesh) noexcept {
    if (!skinned_mesh_bones::ValidInput(bones, removal, mesh)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (removal.bakePose.IsEmpty()) {
        return Result<void>::Success();
    }

    Allocator& temporary =
        removal.scratch != nullptr ? *removal.scratch : mesh.influences.GetAllocator();
    Array<uint16> replacements(temporary);
    auto removes = skinned_mesh_bones::FindReplacements(bones, removal.bonesToRemove, replacements);
    if (!removes) {
        return Result<void>::Failure(removes.Error());
    }

    return removes.Value() ? skin_pose_bake::BakeRemovedBones(bones, removal.bakePose,
                                                              replacements.View(), temporary, mesh)
                           : Result<void>::Success();
}

} // namespace rocks
