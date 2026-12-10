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
    // firstPoint + pointCount)의 월드 (x, y)이고 높이 범위는 bounds.min.z–bounds.max.z다.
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
};

} // namespace rocks
