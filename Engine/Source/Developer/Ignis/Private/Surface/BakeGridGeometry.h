#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector2.h>

namespace rocks::bake_surface {

// 격자에 덮을 삼각형 범위다. 재질 공간은 캔버스 삼각형 둘(BakeCanvasGeometry), 인스턴스 공간은 굽기
// LOD 메시의 section이다.
struct BakeGridGeometry {
    // 메시 전체의 index다(삼각형 t의 꼭짓점 = indices[t × 3 + 0..2]).
    Span<const uint32> indices;
    // 정점마다의 격자 UV다(인스턴스 공간은 라이트맵 UV 채널).
    Span<const Vec2> uvs;
    // 덮을 삼각형이다. 번호는 메시 전체 번호다.
    uint32 firstTriangle = 0;
    uint32 triangleCount = 0;
};

// 재질 공간 캔버스의 삼각형 둘이다(BakeCanvasUvs와 같은 꼭짓점 순서).
ROCKS_IGNIS_API BakeGridGeometry BakeCanvasGeometry() noexcept;

} // namespace rocks::bake_surface
