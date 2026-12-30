#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <Prefab/PrefabOverride.h>
#include <Prefab/PrefabPlacement.generated.h>
#include <PrefabEditor/PrefabPlacementSoftValues.h>

#include "PrefabOverrideSoftUses.h"

// 프리팹 배치 원소의 Soft 값 수집 hook이다(Docs/Design/Prefab/28-Pf7gOverrideMigration.ko.md
// 16.36.3절 N3).
namespace rocks {

namespace prefab_placement_soft_values {

Result<void> CollectPlacementSoftUses(Allocator& allocator, TypeRegistry& types,
                                      const InstancedStruct<>& element,
                                      Array<WorldBodySoftUse>& uses) noexcept {
    const PrefabPlacement* placement = element.Get<PrefabPlacement>();
    if (placement == nullptr) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    return prefab_editor_detail::CollectPrefabOverrideSoftUses(allocator, types,
                                                               placement->overrides, uses);
}

constexpr LevelPlacementSoftValuesHook PlacementSoftValuesHook{&CollectPlacementSoftUses};

} // namespace prefab_placement_soft_values

Result<AssetTypeHookRegistration>
RegisterPrefabPlacementSoftValues(AssetTypeHookTable& table) noexcept {
    return RegisterLevelPlacementSoftValues(table, GeneratedType<PrefabPlacement>::Id(),
                                            prefab_placement_soft_values::PlacementSoftValuesHook);
}

} // namespace rocks
