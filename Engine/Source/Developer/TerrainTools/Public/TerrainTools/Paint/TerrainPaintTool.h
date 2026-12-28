#pragma once

#include <Base/Types.h>

namespace rocks {

// 칠 layer의 weight를 붓으로 고치는 도구다(Docs/Design/Terrain 8.10.2절).
enum class TerrainPaintTool : uint8 {
    // 고른 layer를 올리거나 내린다.
    Paint,
    // 둘레와 고르게 한다.
    Smooth,
    // 처음 누른 자리의 weight에 맞춘다.
    Flatten,
    // 잡음을 섞는다.
    Noise
};

} // namespace rocks
