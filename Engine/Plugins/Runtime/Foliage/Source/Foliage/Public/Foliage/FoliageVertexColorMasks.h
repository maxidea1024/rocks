#pragma once

#include <Foliage/FoliageVertexColorMask.h>
#include <Meta/Annotations.h>

namespace rocks {

// 정점 색 채널 넷의 규칙이다. 켠 채널을 모두 지나야 놓는다(Docs/Design/Foliage 9.4절 — UE
// VertexColorMaskByChannel).
ROCKS_STRUCT()
struct FoliageVertexColorMasks {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Vertex Color Mask")
    FoliageVertexColorMask red;
    ROCKS_PROPERTY(Edit, Category = "Vertex Color Mask")
    FoliageVertexColorMask green;
    ROCKS_PROPERTY(Edit, Category = "Vertex Color Mask")
    FoliageVertexColorMask blue;
    ROCKS_PROPERTY(Edit, Category = "Vertex Color Mask")
    FoliageVertexColorMask alpha;
};

} // namespace rocks
