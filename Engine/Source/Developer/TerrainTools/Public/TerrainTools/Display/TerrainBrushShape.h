#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>

namespace rocks {

// 원형 붓의 감쇠 모양이다(Docs/Design/Terrain 8.1절 — UE 원형 붓 넷). 번호는 M_TerrainBrush의
// Shape 값이다.
enum class TerrainBrushShape : uint8 {
    Linear = 0,
    Smooth = 1,
    Spherical = 2,
    Tip = 3,
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
