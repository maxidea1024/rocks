#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector2.h>
#include <DynamicMesh/MeshOverlay.h>

namespace rocks::detail {

// 삼각형의 코너가 쓰는 UV다. 층이 없거나 삼각형에 값이 없으면 (0, 0)이다. 그리기와 충돌이 함께
// 쓴다.
inline Vec2 CornerUv(const MeshUvOverlay* layer, uint32 triangle, uint32 corner) noexcept {
    return layer == nullptr || !layer->IsTriangleSet(triangle)
               ? Vec2()
               : layer->GetValue(layer->TriangleElements(triangle)[corner]);
}

} // namespace rocks::detail
