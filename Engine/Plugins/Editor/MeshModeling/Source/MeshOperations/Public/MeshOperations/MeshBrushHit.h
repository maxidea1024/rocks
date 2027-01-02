#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>

namespace rocks {

// 붓이 면에 닿은 자리다(MeshBrushSurface::Trace).
struct MeshBrushHit {
    uint32 triangle = 0;
    Vec3d position{};
    // 겉을 향한 단위 법선이다.
    Vec3d normal{};
    // 광선의 시작에서 잰 거리다.
    double distance = 0.0;
};

} // namespace rocks
