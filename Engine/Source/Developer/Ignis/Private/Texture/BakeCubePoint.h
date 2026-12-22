#pragma once

#include <Base/Types.h>

namespace rocks::bake_texture {

// 방향이 닿는 cube 면과 그 면의 [−1, 1] 좌표다.
struct BakeCubePoint {
    uint32 face = 0;
    double u = 0.0;
    double v = 0.0;
};

} // namespace rocks::bake_texture
