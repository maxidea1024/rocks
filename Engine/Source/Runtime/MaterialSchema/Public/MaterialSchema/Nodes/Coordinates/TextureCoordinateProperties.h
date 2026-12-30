#pragma once

#include <Meta/Annotations.h>

// Texture Coordinate 노드의 속성이다(Docs/Design/MaterialSystem 19.6·19.13절, UE
// UMaterialExpressionTextureCoordinate —
// RE/Public/Materials/MaterialExpressionTextureCoordinate.h). 이름·기본값은 UE와 같다(b 접두를 떼고
// camelCase).
namespace rocks::material {

ROCKS_STRUCT()
struct TextureCoordinateProperties {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Texture Coordinate") int32 coordinateIndex {};
    ROCKS_PROPERTY(Edit, Category = "Texture Coordinate", DisplayName = "UTiling")
    float uTiling = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Texture Coordinate", DisplayName = "VTiling")
    float vTiling = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Texture Coordinate") bool unMirrorU {};
    ROCKS_PROPERTY(Edit, Category = "Texture Coordinate") bool unMirrorV {};
};

} // namespace rocks::material
