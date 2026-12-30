#pragma once

#include <Base/Guid.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// 화면에서 고른 지형 spline의 점이나 segment 하나다(Docs/Design/Terrain 8.12.5절).
struct TerrainSplineHit {
    // spline을 가진 지형이다.
    Guid terrain{};
    // TerrainSplinePoint나 TerrainSplineSegment다.
    ObjectHandle object{};
    bool isSegment = false;
};

} // namespace rocks
