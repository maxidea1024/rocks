#pragma once

#include <Meta/Annotations.h>
#include <TerrainMaterial/Nodes/TerrainLayerCoordsEnums.h>

namespace rocks {

// Terrain.LayerCoords 노드의 속성이다(Docs/Design/Terrain 14.6.3절, UE
// UMaterialExpressionLandscapeLayerCoords). customUvType이 None이 아니면 나머지는 쓰지 않는다.
ROCKS_STRUCT()
struct TerrainLayerCoordsProperties {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Layer Coords")
    TerrainCoordMappingType mappingType = TerrainCoordMappingType::Auto;
    ROCKS_PROPERTY(Edit, Category = "Layer Coords")
    TerrainCustomUvType customUvType = TerrainCustomUvType::None;
    // 텍스처 한 장이 덮는 지형 vertex 칸 수다(0이면 1).
    ROCKS_PROPERTY(Edit, Category = "Layer Coords") float mappingScale = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Layer Coords", Units = "Degrees")
    float mappingRotation = 0.0f;
    // 회전과 크기 뒤에 더하는 값이다(텍스처 한 장이 1).
    ROCKS_PROPERTY(Edit, Category = "Layer Coords") float mappingPanU = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Layer Coords") float mappingPanV = 0.0f;
};

} // namespace rocks
