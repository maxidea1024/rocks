#pragma once

#include <Core/Math/Vector3.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// Terrain.LayerWeight 노드의 속성이다(Docs/Design/Terrain 14.6.3절, UE
// UMaterialExpressionLandscapeLayerWeight).
ROCKS_STRUCT()
struct TerrainLayerWeightProperties {
    ROCKS_GENERATED_BODY()

    // 칠 layer 이름이다.
    ROCKS_PROPERTY(Edit, Category = "Layer Weight") Name parameterName;
    // 머티리얼 미리보기의 weight다(0도 그대로 쓴다).
    ROCKS_PROPERTY(Edit, Category = "Layer Weight") float previewWeight = 0.0f;
    // Base 입력을 연결하지 않았을 때의 값이다.
    ROCKS_PROPERTY(Edit, Category = "Layer Weight") Vec3 constBase;
};

} // namespace rocks
