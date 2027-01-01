#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <Prefab/PrefabOverride.h>
#include <Prefab/PrefabPlacement.generated.h>
#include <Prefab/PrefabRevision.h>
#include <PrefabEditor/PrefabPlacementTypes.h>

// 프리팹 배치 원소의 노드 타입 수집 hook이다(Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.3절 B5).
namespace rocks {

namespace prefab_placement_types {

Result<void> CollectPlacementTypes(const InstancedStruct<>& element, Array<TypeId>& out) noexcept {
    const PrefabPlacement* placement = element.Get<PrefabPlacement>();
    if (placement == nullptr) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    return AppendPrefabAddedTypes(placement->overrides, {}, out);
}

Result<void> CollectPlacementClassUses(Allocator& allocator, const InstancedStruct<>& element,
                                       Array<Guid>& out) noexcept {
    const PrefabPlacement* placement = element.Get<PrefabPlacement>();
    if (placement == nullptr) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    return CollectPrefabOverrideGuids(allocator, placement->overrides, out);
}

Result<void> CollectPlacementSources(const InstancedStruct<>& element,
                                     Array<AssetId>& out) noexcept {
    const PrefabPlacement* placement = element.Get<PrefabPlacement>();
    if (placement == nullptr) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    if (!placement->prefab.asset.IsNull()) {
        if (auto pushed = out.TryPushBack(placement->prefab.asset); !pushed) {
            return pushed;
        }
    }

    for (const PrefabAddedNode& node : placement->overrides.added) {
        if (node.kind != PrefabAddedNodeKind::NestedInstance || node.prefab.asset.IsNull()) {
            continue;
        }

        if (auto pushed = out.TryPushBack(node.prefab.asset); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

constexpr LevelPlacementTypesHook PlacementTypesHook{
    &CollectPlacementTypes, &CollectPlacementClassUses, &CollectPlacementSources};

} // namespace prefab_placement_types

Result<AssetTypeHookRegistration> RegisterPrefabPlacementTypes(AssetTypeHookTable& table) noexcept {
    return RegisterLevelPlacementTypes(table, GeneratedType<PrefabPlacement>::Id(),
                                       prefab_placement_types::PlacementTypesHook);
}

} // namespace rocks
