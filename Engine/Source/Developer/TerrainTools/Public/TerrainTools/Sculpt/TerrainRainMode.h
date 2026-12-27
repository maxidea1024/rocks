#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// Hydro Erosion의 비가 붓 안에 퍼지는 방식이다(Docs/Design/Terrain 8.9.5절 — UE
// ELandscapeToolHydroErosionMode, 값도 같다).
ROCKS_ENUM()
enum class TerrainRainMode : uint8 {
    // 잡음을 따라 어떤 곳에는 오고 어떤 곳에는 오지 않는다.
    Scattered ROCKS_ENUMERATOR(DisplayName = "Both") = 0,
    // 어디나 온다. 양은 잡음을 따라 다르다.
    Everywhere ROCKS_ENUMERATOR(DisplayName = "Positive") = 1
};

} // namespace rocks
