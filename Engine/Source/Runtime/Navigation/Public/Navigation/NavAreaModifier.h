#pragma once

#include <Base/Types.h>
#include <Core/Math/Shapes.h>

namespace rocks {

// 바꾸기 없는 modifier의 replaceArea 값이다.
inline constexpr int NavNoReplaceArea = -1;

// area modifier 모양이다(UE ENavigationShapeType — Docs/Design/Navigation 2.6절).
enum class NavAreaShape : uint8 {
    // bounds가 칠할 월드 AABB다.
    Box,
    // 수직 원기둥이다. 밑면 중심은 (bounds 중심 x·y, bounds.min.z), 높이는 bounds 높이, 반경은
    // radius다.
    Cylinder,
    // 수평 convex 다각형 기둥이다. 꼭짓점은 NavGeometry::modifierPoints[firstPoint,
    // firstPoint + pointCount)의 월드 (x, y)이고 높이 범위는 bounds.min.z–bounds.max.z다. 점은
    // 볼록 hull 차례(4 cm 안 점 합침, 연속 중복 없음)여야 한다 — AddConvexModifier·AddBoxModifier가
    // 그렇게 만든다. 직접 넣은 오목·중복 점은 검사하지 않고 UE와 다른 모양을 칠할 수 있다.
    Convex
};

// area modifier 하나다(UE FAreaNavModifier — Docs/Design/Navigation 2.6절 NV3a). 모양 안의 걸을 수
// 있는 span을 area로 칠하거나(replaceArea가 NavNoReplaceArea), area가 replaceArea인 span만 area로
// 바꾼다. 빌드가 agent 반경·cellHeight만큼 넓혀 칠한다. 만들 때는 NavGeometry의 Add*Modifier를
// 쓴다(UE 모양 규칙).
struct NavAreaModifier {
    NavAreaShape shape = NavAreaShape::Box;
    Box<double> bounds;
    double radius = 0.0;
    uint32 firstPoint = 0;
    uint32 pointCount = 0;
    uint8 area = 0;
    int replaceArea = NavNoReplaceArea;
    // 칠하기 아래 넓힘에 agent 높이를 더한다(UE bIncludeAgentHeight — Docs/Design/Navigation
    // 2.7.2절). 만든 뒤 쓰는 쪽이 정한다(NavModifierComponent).
    bool includeAgentHeight = false;
};

} // namespace rocks
