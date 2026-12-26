#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Math/Vector2.h>
#include <TerrainTools/Display/TerrainBrushShape.h>

namespace rocks {

// 화면에 보일 원형 붓이다(Docs/Design/Terrain 7.8.3절). 길이의 단위는 지형 정점이다: 지형을
// 돌리거나 X와 Y scale이 달라도 실제로 칠해지는 모양 그대로 보인다.
//
// 사용 예:
//   TerrainBrushDisplay brush;
//   brush.center = Vec2(120.5f, 64.0f);
//   brush.radius = 20.0f;
//   (void)display.SetBrush(terrainGuid, brush);
struct TerrainBrushDisplay {
    // 붓 중심의 정점 좌표다(지형 전체 좌표 — component의 sectionBase와 같은 공간).
    Vec2 center{};
    // 바깥 반경이다. 0보다 커야 한다.
    float radius = 1.0f;
    // 반경 가운데 값이 줄어드는 바깥 부분의 비율(0–1)이다. 0이면 반경 안이 모두 1이다.
    float falloff = 0.5f;
    TerrainBrushShape shape = TerrainBrushShape::Smooth;
    // 칠할 수 있는 자리인지다. 아니면 빨간색으로 그린다(잠긴 레벨, 대상 layer 없음 등).
    bool canPaint = true;

    bool operator==(const TerrainBrushDisplay&) const noexcept = default;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
