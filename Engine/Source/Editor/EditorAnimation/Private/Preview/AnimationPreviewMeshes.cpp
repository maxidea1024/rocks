#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationPreviewMeshes.h"

#include "../Graph/AnimationGraphAssetMatch.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Algorithms.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Object/NativeClass.h>

namespace rocks::editor {

Result<AnimationPreviewMeshPick> AnimationPreviewMeshes::Find(EditorPackageSet& packages,
                                                              AssetId skeleton, AssetId own,
                                                              Allocator& allocator) noexcept {
    using PickResult = Result<AnimationPreviewMeshPick>;
    AnimationPreviewMeshPick pick;
    if (skeleton.IsNull()) {
        return PickResult::Success(pick);
    }

    if (!own.IsNull()) {
        const auto checked = Check(packages, skeleton, own);
        if (!checked) {
            return PickResult::Failure(checked.Error());
        }

        pick.issue = checked.Value();
        if (pick.issue == AnimationPreviewMeshIssue::None) {
            pick.mesh = own;
            return PickResult::Success(pick);
        }
    }

    Array<AssetId> meshes(allocator);
    if (auto collected = Collect(packages, skeleton, meshes); !collected) {
        return PickResult::Failure(collected.Error());
    }

    if (!meshes.IsEmpty()) {
        pick.mesh = meshes[0];
    }

    return PickResult::Success(pick);
}

Result<void> AnimationPreviewMeshes::Collect(EditorPackageSet& packages, AssetId skeleton,
                                             Array<AssetId>& out) noexcept {
    if (skeleton.IsNull()) {
        return Result<void>::Success();
    }

    const AssetIndex* const index = packages.Index();
    if (index == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // SkeletalMesh에는 파생 클래스가 없다.
    Array<const AssetIndexEntry*> meshes(out.GetAllocator());
    if (auto listed = index->ListByType(ObjectTypeIdOf<SkeletalMesh>(), nullptr, meshes); !listed) {
        return listed;
    }

    usize count = 0;
    for (const AssetIndexEntry* const mesh : meshes) {
        if (UsesAnimationSkeleton(packages, mesh->id, skeleton)) {
            meshes[count++] = mesh;
        }
    }

    const Span<const AssetIndexEntry*> found(meshes.Data(), count);
    algo::Sort(found, [](const AssetIndexEntry* left, const AssetIndexEntry* right) noexcept {
        return StringView::CompareBytes(left->key.View(), right->key.View()) < 0;
    });
    if (auto reserved = out.TryReserve(out.Size() + count); !reserved) {
        return reserved;
    }

    for (const AssetIndexEntry* const mesh : found) {
        // 자리를 미리 잡았다.
        (void)out.TryPushBack(mesh->id);
    }

    return Result<void>::Success();
}

Result<AnimationPreviewMeshIssue> AnimationPreviewMeshes::CheckMesh(EditorPackageSet& packages,
                                                                    AssetId mesh) noexcept {
    using CheckResult = Result<AnimationPreviewMeshIssue>;
    const AssetIndex* const index = packages.Index();
    if (index == nullptr) {
        return CheckResult::Failure(ErrorCode::NotReady);
    }

    // 같은 id의 파일이 둘이어도 고를 수 없으니 없는 것과 같다.
    const auto entry = index->FindById(mesh);
    if (!entry) {
        return CheckResult::Success(AnimationPreviewMeshIssue::Missing);
    }

    return CheckResult::Success(entry.Value()->type == ObjectTypeIdOf<SkeletalMesh>()
                                    ? AnimationPreviewMeshIssue::None
                                    : AnimationPreviewMeshIssue::NotSkeletalMesh);
}

Result<AnimationPreviewMeshIssue>
AnimationPreviewMeshes::Check(EditorPackageSet& packages, AssetId skeleton, AssetId mesh) noexcept {
    using CheckResult = Result<AnimationPreviewMeshIssue>;
    auto checked = CheckMesh(packages, mesh);
    if (!checked || checked.Value() != AnimationPreviewMeshIssue::None) {
        return checked;
    }

    // 빈 스켈레톤에는 UsesAnimationSkeleton이 무엇이든 맞다고 한다.
    const bool isUsable = !skeleton.IsNull() && UsesAnimationSkeleton(packages, mesh, skeleton);
    return CheckResult::Success(isUsable ? AnimationPreviewMeshIssue::None
                                         : AnimationPreviewMeshIssue::OtherSkeleton);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
