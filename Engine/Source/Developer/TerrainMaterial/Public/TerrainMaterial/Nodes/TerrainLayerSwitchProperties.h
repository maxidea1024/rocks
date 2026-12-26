#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// Terrain.LayerSwitch 노드의 속성이다(Docs/Design/Terrain 14.6.3절, UE
// UMaterialExpressionLandscapeLayerSwitch).
ROCKS_STRUCT()
struct TerrainLayerSwitchProperties {
    ROCKS_GENERATED_BODY()

    // 칠 layer 이름이다.
    ROCKS_PROPERTY(Edit, Category = "Layer Switch") Name parameterName;
    // 머티리얼 미리보기에서 layer가 있는 것으로 보는가다.
    ROCKS_PROPERTY(Edit, Category = "Layer Switch") bool previewUsed = true;
};

} // namespace rocks
