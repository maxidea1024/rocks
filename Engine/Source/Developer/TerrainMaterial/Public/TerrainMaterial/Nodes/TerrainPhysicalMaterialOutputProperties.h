#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <TerrainMaterial/Nodes/TerrainPhysicalMaterialInput.h>

namespace rocks {

// Terrain.PhysicalMaterialOutput 노드의 속성이다(Docs/Design/Terrain 14.6.3절, UE
// UMaterialExpressionLandscapePhysicalMaterialOutput).
ROCKS_STRUCT()
struct TerrainPhysicalMaterialOutputProperties {
    ROCKS_GENERATED_BODY()

    explicit TerrainPhysicalMaterialOutputProperties(Allocator& allocator) noexcept
        : inputs(allocator) {
    }

    // 최대 MaxTerrainPhysicalMaterialOutputInputs개다. 순서가 출력 번호다.
    ROCKS_PROPERTY(Edit, Category = "Physical Material Output")
    Array<TerrainPhysicalMaterialInput> inputs;
};

} // namespace rocks
