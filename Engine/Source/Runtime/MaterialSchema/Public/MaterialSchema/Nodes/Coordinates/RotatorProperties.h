#pragma once

#include <Meta/Annotations.h>

// Rotator 노드의 속성이다(Docs/Design/MaterialSystem 19.6·19.13절, UE UMaterialExpressionRotator —
// RE/Public/Materials/MaterialExpressionRotator.h). 이름·기본값은 UE와 같다(b 접두를 떼고
// camelCase).
namespace rocks::material {

ROCKS_STRUCT()
struct RotatorProperties {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Rotator") float centerX = 0.5f;
    ROCKS_PROPERTY(Edit, Category = "Rotator") float centerY = 0.5f;
    ROCKS_PROPERTY(Edit, Category = "Rotator") float speed = 0.25f;
    ROCKS_PROPERTY(Edit, Category = "Rotator") uint32 constCoordinate = 0;
};

} // namespace rocks::material
