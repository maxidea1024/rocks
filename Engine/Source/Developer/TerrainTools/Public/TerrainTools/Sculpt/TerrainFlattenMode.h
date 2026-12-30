#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// Flatten 도구가 높이를 옮기는 방식이다(Docs/Design/Terrain 8.9.2절 — UE ELandscapeToolFlattenMode,
// 값도 같다).
ROCKS_ENUM()
enum class TerrainFlattenMode : uint8 {
    // 올리기도 하고 내리기도 한다.
    Both ROCKS_ENUMERATOR(DisplayName = "Both") = 0,
    // 기준보다 낮은 곳만 올린다.
    Raise ROCKS_ENUMERATOR(DisplayName = "Raise") = 1,
    // 기준보다 높은 곳만 내린다.
    Lower ROCKS_ENUMERATOR(DisplayName = "Lower") = 2,
    // 기준에서 가장 가까운 계단 높이로 옮긴다.
    Interval ROCKS_ENUMERATOR(DisplayName = "Interval") = 3,
    // 간격마다 계단을 만든다.
    Terrace ROCKS_ENUMERATOR(DisplayName = "Terrace") = 4
};

} // namespace rocks
