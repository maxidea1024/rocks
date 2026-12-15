#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <Prefab/PrefabPlacement.generated.h>
#include <Prefab/PrefabSpawn.h>
#include <PrefabEditor/PrefabPlacementEntityValues.h>
#include "PrefabOverrideEntityRemap.h"

// 프리팹 배치 원소의 payload Entity 값 수집 hook이다(Docs/Design/Prefab/31-GroupDuplicate.ko.md
// 16.39.2절 PA1f3c4).
namespace rocks {

namespace prefab_placement_entity_values {

Result<void> CollectPlacementEntityValues(Allocator& allocator, const InstancedStruct<>& element,
                                          Array<LevelPlacementEntityValue>& out) noexcept {
    const PrefabPlacement* placement = element.Get<PrefabPlacement>();
    if (placement == nullptr) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    Array<Guid> values(allocator);
    if (auto collected = prefab_editor_detail::CollectPrefabOverrideSetEntities(
            allocator, placement->overrides, values);
        !collected) {
        return collected;
    }

    if (auto reserved = out.TryReserve(out.Size() + values.Size()); !reserved) {
        return reserved;
    }

    const Span<const Guid> frame = placement->entityFrame.View();
    for (const Guid& value : values) {
        (void)out.TryPushBack(LevelPlacementEntityValue{
            value, PrefabInstanceEntity(placement->instanceGuid, frame, value)});
    }

    return Result<void>::Success();
}

constexpr LevelPlacementEntityValuesHook PlacementEntityValuesHook{&CollectPlacementEntityValues};

} // namespace prefab_placement_entity_values

Result<AssetTypeHookRegistration>
RegisterPrefabPlacementEntityValues(AssetTypeHookTable& table) noexcept {
    return RegisterLevelPlacementEntityValues(
        table, GeneratedType<PrefabPlacement>::Id(),
        prefab_placement_entity_values::PlacementEntityValuesHook);
}

} // namespace rocks
