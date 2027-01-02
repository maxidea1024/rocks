#pragma once

#include <Base/Types.h>

namespace rocks {

// 붓이 닿은 정점이다. distance는 붓의 가운데에서 잰 거리다(곧은 거리거나 겉을 따라간 거리).
struct MeshBrushVertex {
    uint32 vertex = 0;
    double distance = 0.0;
};

} // namespace rocks
