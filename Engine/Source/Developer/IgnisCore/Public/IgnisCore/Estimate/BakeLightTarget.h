#pragma once

#include <Core/Math/Vector3.h>

namespace rocks::ignis {

// 그림자 광선이 향하는 곳이다.
struct BakeLightTarget {
    // 광원 위의 점이다. isDirection이면 광원 쪽 단위 벡터다.
    Vec3d value;
    bool isDirection = false;
};

} // namespace rocks::ignis
