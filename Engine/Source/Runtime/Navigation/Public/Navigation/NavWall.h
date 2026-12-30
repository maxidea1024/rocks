#pragma once

#include <Core/Math/Vector3.h>

namespace rocks {

// 가장 가까운 벽이다(NavMesh::FindNearestWall의 결과). 월드 좌표(cm)다.
struct NavWall {
    // 벽 위에서 가장 가까운 자리다.
    Vec3d location;
    // 투영한 자리에서 location까지의 수평 거리다.
    double distance = 0.0;
};

} // namespace rocks
