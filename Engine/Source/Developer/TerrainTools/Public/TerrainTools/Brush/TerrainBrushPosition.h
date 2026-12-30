#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Math/Vector2.h>

namespace rocks {

// 도구를 누른 채 포인터가 지나간 자리 하나다(Docs/Design/Terrain 8.9.2절 — UE
// FLandscapeToolInteractorPosition).
struct TerrainBrushPosition {
    // 정점 좌표다(지형 전체 좌표 — 정점 사이의 자리도 된다).
    Vec2d position{};
    // 그때 Shift를 누르고 있었다(Sculpt는 내린다).
    bool isInverted = false;
    // 그때의 펜 압력(0–1)이다. 마우스는 1이다. 도구 세기에 곱한다.
    float pressure = 1.0f;
    // 그때 Ctrl을 누르고 있었다(배타로 칠할지를 정한다 — TerrainPaintValues::IsExclusive).
    bool isAlternate = false;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
