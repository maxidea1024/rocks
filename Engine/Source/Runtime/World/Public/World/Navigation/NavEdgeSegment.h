#pragma once

#include <Core/Math/Vector3.h>

namespace rocks {

// 회피가 넘지 않을 navmesh 경계 선분이다(Docs/Design/AiRuntime 10.7절 — UE FNavEdgeSegment). 점은
// 월드 좌표(cm)다.
struct NavEdgeSegment {
    Vec3d p0{};
    Vec3d p1{};
};

} // namespace rocks
