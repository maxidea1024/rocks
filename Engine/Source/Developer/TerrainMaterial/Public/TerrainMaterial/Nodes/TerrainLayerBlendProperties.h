#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <TerrainMaterial/Nodes/TerrainBlendLayer.h>

namespace rocks {

// Terrain.LayerBlend 노드의 속성이다(Docs/Design/Terrain 14.6.3절, UE
// UMaterialExpressionLandscapeLayerBlend).
ROCKS_STRUCT()
struct TerrainLayerBlendProperties {
    ROCKS_GENERATED_BODY()

    explicit TerrainLayerBlendProperties(Allocator& allocator) noexcept : layers(allocator) {
    }

    // 섞을 layer들이다. 핀 순서가 이 순서이고, AlphaBlend끼리는 뒤의 것이 위에 덮인다.
    ROCKS_PROPERTY(Edit, Category = "Layer Blend") Array<TerrainBlendLayer> layers;
};

} // namespace rocks
