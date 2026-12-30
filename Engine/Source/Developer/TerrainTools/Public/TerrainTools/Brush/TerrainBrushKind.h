#pragma once

#include <Base/Types.h>

namespace rocks {

// 붓이 정점을 고르는 방식이다(Docs/Design/Terrain 8.9.4절 — UE의 붓 묶음).
enum class TerrainBrushKind : uint8 {
    // 반경과 감쇠를 가진 원이다.
    Circle,
    // 그림 하나를 포인터 자리에 찍는다. 끄는 방향을 따라 돌 수 있다.
    Alpha,
    // 되풀이해 깔아 둔 그림을 원 안에서만 드러낸다.
    Pattern,
    // 포인터 아래의 component를 통째로 고른다.
    Component,
    // 영역 상자의 안이다(TerrainRegionBox). 복사한 지형을 붙이는 도구에만 있다.
    Region
};

// 붓 종류의 수다.
inline constexpr usize TerrainBrushKindCount = 5;

} // namespace rocks
