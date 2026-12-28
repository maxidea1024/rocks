#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 원형 붓의 감쇠 모양이다(Docs/Design/Terrain 8.1절 — UE 원형 붓 넷). 번호는 M_TerrainBrush의
// Shape 값이다.
ROCKS_ENUM()
enum class TerrainBrushShape : uint8 {
    // 일정하게 줄어든다.
    Linear ROCKS_ENUMERATOR(DisplayName = "Linear") = 0,
    // 양 끝이 부드럽다.
    Smooth ROCKS_ENUMERATOR(DisplayName = "Smooth") = 1,
    // 가운데는 부드럽고 가장자리는 가파르다.
    Spherical ROCKS_ENUMERATOR(DisplayName = "Spherical") = 2,
    // 가운데는 뾰족하고 가장자리는 부드럽다.
    Tip ROCKS_ENUMERATOR(DisplayName = "Tip") = 3
};

} // namespace rocks
