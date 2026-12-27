#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// Terrain.LayerSample 노드의 속성이다(Docs/Design/Terrain 14.6.3절, UE
// UMaterialExpressionLandscapeLayerSample).
ROCKS_STRUCT()
struct TerrainLayerSampleProperties {
    ROCKS_GENERATED_BODY()

    // 칠 layer 이름이다.
    ROCKS_PROPERTY(Edit, Category = "Layer Sample") Name parameterName;
    // 머티리얼 미리보기의 weight다(0도 그대로 쓴다).
    ROCKS_PROPERTY(Edit, Category = "Layer Sample") float previewWeight = 0.0f;
};

} // namespace rocks
