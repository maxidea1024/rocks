#pragma once

#include <Base/Types.h>

namespace rocks {

// 붓으로 높이를 고치는 도구다(Docs/Design/Terrain 8.9.2절과 8.9.5절).
enum class TerrainSculptTool : uint8 {
    // 올린다. Shift를 누르면 내린다.
    Sculpt,
    // edit layer의 변화를 지운다.
    Erase,
    // 둘레와 고르게 한다.
    Smooth,
    // 고른 높이로 맞춘다.
    Flatten,
    // 잡음을 더한다.
    Noise,
    // 가파른 곳을 무너뜨린다.
    Erosion,
    // 비를 내려 물길을 판다.
    HydroErosion
};

} // namespace rocks
