#include "SkeletonSubject.h"

#include <Animation/Skeleton.generated.h>
#include <Animation/Skeleton.h>
#include <AssetDatabase/AssetIndex.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Object/NativeClass.h>

namespace rocks::editor {

Result<AssetId> FindFirstUser(const AssetIndex& index, AssetId asset, TypeId type) noexcept {
    SystemAllocator allocator;
    Array<const AssetIndexEntry*> users(allocator);
    if (auto listed =
            index.Referencers(asset, DependencyKindBit(PackageDependencyKind::Hard), users);
        !listed) {
        return Result<AssetId>::Failure(listed.Error());
    }

    for (const AssetIndexEntry* user : users) {
        if (user->type == type) {
            return Result<AssetId>::Success(user->id);
        }
    }

    return Result<AssetId>::Success(AssetId{});
}

Result<AssetId> FindFirstDependency(const AssetIndex& index, AssetId asset, TypeId type) noexcept {
    SystemAllocator allocator;
    Array<const PackageDependencyEntry*> used(allocator);
    if (auto listed =
            index.Dependencies(asset, DependencyKindBit(PackageDependencyKind::Hard), used);
        !listed) {
        return Result<AssetId>::Failure(listed.Error());
    }

    for (const PackageDependencyEntry* one : used) {
        const auto entry = index.FindById(one->asset);
        if (entry && entry.Value()->type == type) {
            return Result<AssetId>::Success(one->asset);
        }
    }

    return Result<AssetId>::Success(AssetId{});
}

Result<AssetId> FindSkeletonMesh(const AssetIndex& index, AssetId skeleton) noexcept {
    return FindFirstUser(index, skeleton, ObjectTypeIdOf<SkeletalMesh>());
}

Result<AssetId> FindClipMesh(const AssetIndex& index, AssetId clip) noexcept {
    auto skeleton = FindFirstDependency(index, clip, ObjectTypeIdOf<Skeleton>());
    if (!skeleton || skeleton.Value().IsNull()) {
        return skeleton;
    }

    return FindSkeletonMesh(index, skeleton.Value());
}

} // namespace rocks::editor
