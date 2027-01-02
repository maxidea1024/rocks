#include <Prefab/PrefabPlacementSupply.h>

namespace rocks {

namespace prefab_placement_supply {

Result<PrefabPlacementSource> Resolve(AssetId asset, AssetDiagnostic* failure,
                                      void* user) noexcept {
    return static_cast<PrefabPlacementSupply*>(user)->Resolve(asset, failure);
}

Result<void> Adapt(PrefabPlacement& placement, AssetDiagnostic* failure, void* user) noexcept {
    return static_cast<PrefabPlacementSupply*>(user)->Adapt(placement, failure);
}

} // namespace prefab_placement_supply

Result<void> PrefabPlacementSupply::Check(AssetId) const noexcept {
    return Result<void>::Success();
}

Result<void> PrefabPlacementSupply::Adapt(PrefabPlacement&, AssetDiagnostic*) noexcept {
    return Result<void>::Success();
}

bool PrefabPlacementSupply::AcceptsStaleOverrides() const noexcept {
    return false;
}

PrefabPlacementArchetypes PrefabPlacementSupply::Archetypes() noexcept {
    PrefabPlacementArchetypes archetypes;
    archetypes.resolve = &prefab_placement_supply::Resolve;
    archetypes.adapt = &prefab_placement_supply::Adapt;
    archetypes.acceptStaleOverrides = AcceptsStaleOverrides();
    archetypes.user = this;
    return archetypes;
}

} // namespace rocks
