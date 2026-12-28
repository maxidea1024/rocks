#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 복사한 지형을 붙일 때 어느 정점을 바꾸는지다(Docs/Design/Terrain 8.9.7절 — UE
// ELandscapeToolPasteMode, 값도 같다). 높이로 정하고, 막힌 정점은 weight도 그대로다.
ROCKS_ENUM()
enum class TerrainPasteMode : uint8 {
    // 모두 바꾼다.
    Both ROCKS_ENUMERATOR(DisplayName = "Both") = 0,
    // 높아지는 정점만 바꾼다.
    Raise ROCKS_ENUMERATOR(DisplayName = "Raise") = 1,
    // 낮아지는 정점만 바꾼다.
    Lower ROCKS_ENUMERATOR(DisplayName = "Lower") = 2
};

} // namespace rocks
