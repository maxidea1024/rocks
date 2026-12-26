#pragma once

#include <Base/Types.h>

namespace rocks::render {

// 지형 그리기의 GPU 간추리기 단계다(Docs/Design/Renderer 27.4절, 45.2.12절 TNR1d1).
enum class TerrainDrawPhase : uint8 {
    // 간추리지 않고 그린다(그림자·Wireframe).
    Direct,
    // depth prepass P1·P2다.
    DepthFirst,
    DepthSecond,
    // base pass(F)다.
    Final
};

} // namespace rocks::render
