#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <TerrainMaterial/Nodes/TerrainGrassInput.h>

namespace rocks {

// Terrain.GrassOutput 노드의 속성이다(Docs/Design/Terrain 14.6.3절, UE
// UMaterialExpressionLandscapeGrassOutput). 새 노드는 "Grass" 하나로 시작한다.
ROCKS_STRUCT()
struct TerrainGrassOutputProperties {
    ROCKS_GENERATED_BODY()

    explicit TerrainGrassOutputProperties(Allocator& allocator) noexcept : grassTypes(allocator) {
    }

    // 최대 MaxTerrainGrassOutputInputs개다. 순서가 출력 번호다.
    ROCKS_PROPERTY(Edit, Category = "Grass Output") Array<TerrainGrassInput> grassTypes;
};

} // namespace rocks
