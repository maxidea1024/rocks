#pragma once

#include <Core/Math/Vector3.h>

namespace rocks::ignis {

// 그림자 광선이 출발하는 표면 점이다.
struct BakeShadowPoint {
    Vec3 position;
    // 앞면 쪽 단위 기하 법선이다.
    Vec3 normal;
};

} // namespace rocks::ignis
