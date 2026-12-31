#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphAssetMatch.h"

#include "../AssetObject.h"

#include <Animation/AnimationClip.generated.h>
#include <Animation/AnimationClip.h>
#include <AnimationGraph/AnimationGraph.generated.h>
#include <AnimationGraph/AnimationGraph.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Containers/Array.h>
#include <EditorBackend/AssetEditing/ObjectValue.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

namespace animation_graph_asset_match {

// object가 T면 그 스켈레톤을 out에 쓰고 참이다.
template <class T>
bool ReadSkeleton(EditorPackageSet& packages, ObjectHandle object, ObjectHandle& out) noexcept {
    return ReadObject<T>(packages.Registry(), packages.Access(), object,
                         [&](const T& value) noexcept {
                             out = value.skeleton.Handle();
                             return Result<void>::Success();
                         })
        .IsOk();
}

Result<void> AddCalled(AssetId asset, Array<AssetId>& out) noexcept {
    return asset.IsNull() || out.Contains(asset) ? Result<void>::Success() : out.TryPushBack(asset);
}

// 열린 그래프가 부르는 그래프다.
Result<void> CollectOpen(EditorPackageSet& packages, AssetId graph, Array<AssetId>& out) noexcept {
    const auto object = OpenAssetObject(packages, graph);
    if (!object) {
        return Result<void>::Failure(object.Error());
    }

    return ReadObject<AnimationGraph>(packages.Registry(), packages.Access(), object.Value(),
                                      [&](const AnimationGraph& value) noexcept {
                                          for (const ObjectHandle called : value.graphs.View()) {
                                              if (called.IsNull()) {
                                                  continue;
                                              }

                                              const auto asset = AssetOfObject(packages, called);
                                              if (!asset) {
                                                  return Result<void>::Failure(asset.Error());
                                              }

                                              if (auto added = AddCalled(asset.Value(), out);
                                                  !added) {
                                                  return added;
                                              }
                                          }

                                          return Result<void>::Success();
                                      });
}

// 닫힌 그래프가 저장한 때 부르던 그래프다. 색인에 없으면 없다.
Result<void> CollectSaved(const AssetIndex* index, AssetId graph, Array<AssetId>& out) noexcept {
    const auto entry = index != nullptr
                           ? index->FindById(graph)
                           : Result<const AssetIndexEntry*>::Failure(ErrorCode::NotFound);
    if (!entry) {
        return Result<void>::Success();
    }

    for (const PackageDependencyEntry& dependency : entry.Value()->dependencies) {
        const auto called = index->FindById(dependency.asset);
        if (dependency.kind != PackageDependencyKind::Hard || !called ||
            called.Value()->type != ObjectTypeIdOf<AnimationGraph>()) {
            continue;
        }

        if (auto added = AddCalled(dependency.asset, out); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace animation_graph_asset_match

bool UsesAnimationSkeleton(EditorPackageSet& packages, AssetId asset, AssetId skeleton) noexcept {
    using namespace animation_graph_asset_match;
    if (skeleton.IsNull()) {
        return true;
    }

    if (packages.Find(asset) != nullptr) {
        // 이미 열려 있어 여는 일이 없다.
        const auto object = OpenAssetObject(packages, asset);
        ObjectHandle found;
        const bool isRead =
            object && (ReadSkeleton<AnimationAsset>(packages, object.Value(), found) ||
                       ReadSkeleton<AnimationGraph>(packages, object.Value(), found) ||
                       ReadSkeleton<SkeletalMesh>(packages, object.Value(), found));
        const auto owner = isRead && !found.IsNull()
                               ? AssetOfObject(packages, found)
                               : Result<AssetId>::Failure(ErrorCode::NotFound);
        return owner && owner.Value() == skeleton;
    }

    const AssetIndex* const index = packages.Index();
    const auto entry = index != nullptr
                           ? index->FindById(asset)
                           : Result<const AssetIndexEntry*>::Failure(ErrorCode::NotFound);
    if (!entry) {
        return false;
    }

    for (const PackageDependencyEntry& dependency : entry.Value()->dependencies) {
        if (dependency.asset == skeleton && dependency.kind == PackageDependencyKind::Hard) {
            return true;
        }
    }

    return false;
}

Result<bool> CallsAnimationGraph(EditorPackageSet& packages, AssetId root, AssetId graph,
                                 Allocator& allocator) noexcept {
    using namespace animation_graph_asset_match;
    Array<AssetId> pending(allocator);
    Result<void> added = AddCalled(root, pending);
    // 앞에서부터 보며 부르는 그래프를 뒤에 더한다.
    for (usize at = 0; added && at < pending.Size(); ++at) {
        const AssetId current = pending[at];
        if (current == graph) {
            return Result<bool>::Success(true);
        }

        added = packages.Find(current) != nullptr
                    ? CollectOpen(packages, current, pending)
                    : CollectSaved(packages.Index(), current, pending);
    }

    return added ? Result<bool>::Success(false) : Result<bool>::Failure(added.Error());
}

AnimationGraphAssetFit FitAnimationGraphAsset(EditorPackageSet& packages, AssetId asset,
                                              bool isGraph, const AnimationGraphAssetUser& user,
                                              Allocator& allocator) noexcept {
    if (!UsesAnimationSkeleton(packages, asset, user.skeleton)) {
        const AssetIndex* const index = packages.Index();
        const bool isKnown =
            packages.Find(asset) != nullptr || (index != nullptr && index->FindById(asset));
        return isKnown ? AnimationGraphAssetFit::OtherSkeleton : AnimationGraphAssetFit::Missing;
    }

    if (!isGraph) {
        return AnimationGraphAssetFit::Fits;
    }

    const auto calls = CallsAnimationGraph(packages, asset, user.graph, allocator);
    if (!calls) {
        return AnimationGraphAssetFit::Unreadable;
    }

    return calls.Value() ? AnimationGraphAssetFit::Recursive : AnimationGraphAssetFit::Fits;
}

AssetId ReadAnimationGraphSkeleton(EditorPackageSet& packages, ObjectHandle graph) noexcept {
    ObjectHandle skeleton{};
    if (!animation_graph_asset_match::ReadSkeleton<AnimationGraph>(packages, graph, skeleton) ||
        skeleton.IsNull()) {
        return {};
    }

    const auto owner = AssetOfObject(packages, skeleton);
    return owner ? owner.Value() : AssetId{};
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
