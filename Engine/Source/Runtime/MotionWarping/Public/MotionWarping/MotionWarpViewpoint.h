#pragma once

#include <Core/Math/Vector3.h>

namespace rocks {

// 목표의 규칙이 재기 시작하는 곳이다(Docs/Design/MotionWarping 2.4절). World 공간이다.
struct MotionWarpViewpoint {
    // Actor의 자리다.
    Vec3d location;
    // Actor의 앞 방향이다. 단위 벡터다.
    Vec3d forward = Vec3d(1.0, 0.0, 0.0);
    // 높이의 방향이다. 단위 벡터다.
    Vec3d up = Vec3d(0.0, 0.0, 1.0);
};

} // namespace rocks
