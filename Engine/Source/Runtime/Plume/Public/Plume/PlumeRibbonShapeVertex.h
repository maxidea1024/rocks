#pragma once

#include <Core/Math/Vector2.h>

namespace rocks {

// 리본 단면 정점 하나다(UE FNiagaraRibbonShapeGeometryData::FVertex — Docs/Design/Plume/
// 10-Renderers/10.15-Pu7bRibbonVertexData.ko.md 10.15.3절). 위치는 폭 1 기준(x 옆, y 위)이다.
//
// 사용 예:
//   const PlumeRibbonShapeVertex& vertex = shape.sliceVertices[pairs[0]];
//   const float side = vertex.position.x * width;
//
// 수명: 값 타입이다.
struct PlumeRibbonShapeVertex {
    Vec2 position = Vec2(0.0f, 0.0f);
    Vec2 normal = Vec2(0.0f, 1.0f);
    // 단면을 따라 가는 텍스처 V 좌표다.
    float textureV = 0.0f;
};

} // namespace rocks
