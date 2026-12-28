#include "SkinnedMeshCopy.h"

// 스킨 빌드 결과의 사본(Docs/Design/MeshAnimationAssets 6.8.7절 4)이다. 앞 LOD의 결과를 바꾸지 않고
// pose를 구울 때 쓴다.
namespace rocks::skin_copy {

namespace {

namespace skinned_mesh_copy_file {

Result<void> CopyMesh(const StaticMeshBuildResult& from, StaticMeshBuildResult& out) noexcept {
    out.texCoordChannels = from.texCoordChannels;
    out.bounds = from.bounds;
    out.maxDeviation = from.maxDeviation;
    return out.positions.TryAppend(from.positions.View()) &&
                   out.normals.TryAppend(from.normals.View()) &&
                   out.tangents.TryAppend(from.tangents.View()) &&
                   out.binormalSigns.TryAppend(from.binormalSigns.View()) &&
                   out.texCoords.TryAppend(from.texCoords.View()) &&
                   out.colors.TryAppend(from.colors.View()) &&
                   out.indices.TryAppend(from.indices.View()) &&
                   out.sections.TryAppend(from.sections.View()) &&
                   out.warnings.TryAppend(from.warnings.View())
               ? Result<void>::Success()
               : Result<void>::Failure(ErrorCode::OutOfMemory);
}

} // namespace skinned_mesh_copy_file

} // namespace

Result<void> CopySkinnedMeshBuild(const SkinnedMeshBuildResult& from,
                                  SkinnedMeshBuildResult& out) noexcept {
    if (auto copied = skinned_mesh_copy_file::CopyMesh(from.mesh, out.mesh); !copied) {
        return copied;
    }

    out.influencesPerVertex = from.influencesPerVertex;
    out.weightTotal = from.weightTotal;
    if (!out.influences.TryAppend(from.influences.View()) ||
        !out.boneMap.TryAppend(from.boneMap.View()) ||
        !out.requiredBones.TryAppend(from.requiredBones.View()) ||
        !out.inverseBindMatrices.TryAppend(from.inverseBindMatrices.View()) ||
        !out.profiles.TryReserve(from.profiles.Size()) ||
        !out.morphTargets.TryReserve(from.morphTargets.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    Allocator& allocator = out.influences.GetAllocator();
    for (const SkinWeightProfileBuild& profile : from.profiles) {
        SkinWeightProfileBuild copy(allocator);
        copy.sourceAttribute = profile.sourceAttribute;
        if (auto copied = copy.influences.TryAppend(profile.influences.View()); !copied) {
            return copied;
        }

        // 자리는 위에서 잡았다.
        (void)out.profiles.TryPushBack(Move(copy));
    }

    for (const MorphTargetBuild& morph : from.morphTargets) {
        MorphTargetBuild copy(allocator);
        copy.positionAttribute = morph.positionAttribute;
        copy.normalAttribute = morph.normalAttribute;
        if (auto copied = copy.deltas.TryAppend(morph.deltas.View()); !copied) {
            return copied;
        }

        (void)out.morphTargets.TryPushBack(Move(copy));
    }

    return Result<void>::Success();
}

} // namespace rocks::skin_copy
