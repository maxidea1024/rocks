#pragma once

#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>

namespace rocks {

// segment의 한 끝이 놓이는 자리다(Docs/Design/Terrain 8.13.2절). spline component의 좌표다.
// TerrainSplineConnectionPlace가 점과 socket에서 구한다.
struct TerrainSplinePlace {
    Vec3d location;
    // 앞쪽이 접선이고 roll이 길의 기울기다.
    Rotator<double> rotation;
};

} // namespace rocks
