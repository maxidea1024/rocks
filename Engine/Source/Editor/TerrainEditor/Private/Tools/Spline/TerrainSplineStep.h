#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>

namespace rocks {

// 길을 따라 고른 것을 옮기는 방법이다(Docs/Design/Terrain 8.12.6절 — UE의 Select Spline Points
// 단추들). 앞과 다음은 마지막에 고른 것의 이웃이다.
enum class TerrainSplineStep : uint8 {
    // 길의 처음과 끝으로 옮긴다.
    First,
    // 앞의 것을 더 고른다.
    AddPrevious,
    Previous,
    Next,
    // 다음 것을 더 고른다.
    AddNext,
    Last
};

inline constexpr uint32 TerrainSplineStepCount = 6;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
