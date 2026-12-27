#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// Noise 도구가 높이를 옮기는 방향이다(Docs/Design/Terrain 8.9.2절 — UE ELandscapeToolNoiseMode,
// 값도 같다).
ROCKS_ENUM()
enum class TerrainNoiseMode : uint8 {
    // 올리기도 하고 내리기도 한다.
    Both ROCKS_ENUMERATOR(DisplayName = "Both") = 0,
    // 올리기만 한다.
    Add ROCKS_ENUMERATOR(DisplayName = "Add") = 1,
    // 내리기만 한다.
    Subtract ROCKS_ENUMERATOR(DisplayName = "Sub") = 2
};

} // namespace rocks
