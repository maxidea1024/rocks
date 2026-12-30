#pragma once

#include <Base/Types.h>

namespace rocks {

// 같은 LOD 그룹의 두 지형이 가장자리를 맞댈 수 있는지다(Docs/Design/Terrain 9.3.1절). 여러 까닭이
// 겹치면 먼저 적힌 것이다.
enum class TerrainGroupFit : uint8 {
    Fits,
    // component 크기(quad)가 다르다.
    ComponentSize,
    // scale(Z 포함)이 다르거나 0이다.
    Scale,
    Rotation,
    // component 격자가 맞물리지 않는다.
    Grid,
    // 기준 높이가 다르다.
    Height,
};

} // namespace rocks
