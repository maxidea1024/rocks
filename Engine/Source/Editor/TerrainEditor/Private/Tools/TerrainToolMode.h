#pragma once

#include <Base/Types.h>

namespace rocks {

// 지형 편집 모드의 탭이다(Docs/Design/Terrain 8.9.3절, 8.10.3절 — UE FLandscapeToolMode). 탭마다
// 도구 목록이 있고 마지막에 쓴 도구를 기억한다.
enum class TerrainToolMode : uint8 {
    // 지형을 만들고 component를 고른다.
    Manage,
    // 높이를 고친다.
    Sculpt,
    // 칠 layer의 weight를 고친다.
    Paint
};

inline constexpr usize TerrainToolModeCount = 3;

} // namespace rocks
