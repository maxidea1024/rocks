#pragma once

#include <Core/Math/Vector2.h>
#include <Meta/Annotations.h>

namespace rocks {

// 사용자 리본 단면의 정점 하나다(UE FNiagaraRibbonShapeCustomVertex — Docs/Design/Plume/
// 10-Renderers/10.14-Pu7RibbonMeshLight.ko.md 10.14.2절). 단면 평면 좌표다.
//
// 사용 예:
//   PlumeRibbonShapeCustomVertex vertex;
//   vertex.position = Vec2(0.0f, 1.0f);
//   vertex.normal = Vec2(0.0f, 1.0f);
ROCKS_STRUCT()
struct PlumeRibbonShapeCustomVertex {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() Vec2 position = Vec2(0.0f, 0.0f);
    ROCKS_PROPERTY() Vec2 normal = Vec2(0.0f, 0.0f);
    // 단면을 따라 가는 텍스처 V 좌표다.
    ROCKS_PROPERTY() float textureV = 0.0f;
};

} // namespace rocks
