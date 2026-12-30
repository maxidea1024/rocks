// 등록 전 지형 component 채우기(Docs/Design/Terrain 7.9.3절, 8.5절 TN2d3).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainComponentSetup.h"

#include <Core/Move.h>
#include <Terrain/Components/TerrainCollisionComponent.generated.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <World/World.h>

namespace rocks {

Result<void> TerrainSetupComponent(World& world, ObjectHandle component,
                                   const TerrainComponentPlacement& placement,
                                   TerrainComponentEditData&& editData) noexcept {
    return world.With<TerrainComponent>(
        component, [&](TerrainComponent& value) noexcept -> Result<void> {
            value.sectionBase = placement.sectionBase;
            value.componentSizeQuads = placement.componentSizeQuads;
            value.subsectionSizeQuads = placement.subsectionSizeQuads;
            value.numSubsections = placement.numSubsections;
            if (auto placed = value.SetRelativeLocation(TerrainComponent::ExpectedRelativeLocation(
                    placement.sectionBase, placement.proxySectionBase));
                !placed) {
                return placed;
            }

            return value.SetEditData(Move(editData));
        });
}

Result<void> TerrainSetupCollision(World& world, ObjectHandle component, IntVec2 sectionBase,
                                   IntVec2 proxySectionBase) noexcept {
    return world.With<TerrainCollisionComponent>(
        component, [&](TerrainCollisionComponent& value) noexcept {
            value.sectionBase = sectionBase;
            return value.SetRelativeLocation(
                TerrainComponent::ExpectedRelativeLocation(sectionBase, proxySectionBase));
        });
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
