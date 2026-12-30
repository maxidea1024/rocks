#pragma once

#include <Core/Math/Vector3.h>
#include <World/Navigation/NavPolyRef.h>

namespace rocks {

// navmesh 위 점과 그 점을 품는 다각형이다(Docs/Design/Navigation 3.3·3.5절 — UE FNavLocation).
// location은 Rocks 월드 좌표(cm)다.
struct NavLocation {
    Vec3d location{};
    NavPolyRef polyRef = InvalidNavPolyRef;
};

} // namespace rocks
