#pragma once

#include <Meta/Annotations.h>

namespace rocks {

// 칠할 메시의 정점 색 채널 하나로 자리를 고르는 규칙이다(Docs/Design/Foliage 9.4절 — UE
// FFoliageVertexColorChannelMask).
//
// 사용 예(붉은 값이 반을 넘는 곳에만 놓는다):
//   type.vertexColorMasks.red.enabled = true;
//   type.vertexColorMasks.red.threshold = 0.5f;
ROCKS_STRUCT()
struct FoliageVertexColorMask {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Vertex Color Mask",
                   Help = "Whether this channel limits where foliage is placed.")
    bool enabled = false;
    ROCKS_PROPERTY(Edit, Category = "Vertex Color Mask", EnableIf = "enabled", Min = 0, Max = 1,
                   Help = "Vertex color value needed to place foliage.")
    float threshold = 0.5f;
    ROCKS_PROPERTY(Edit, Category = "Vertex Color Mask", EnableIf = "enabled",
                   Help = "Place foliage where the value is at most the threshold instead of at "
                          "least the threshold.")
    bool invert = false;
};

} // namespace rocks
