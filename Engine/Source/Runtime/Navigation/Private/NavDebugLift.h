#pragma once

#include <Core/Math/Vector3.h>
#include <Navigation/NavMesh.h>

namespace rocks::navigation {

// 올리는 높이에 더하는 agent 반경의 비율이다. 반경이 다른 navmesh가 같은 높이에 겹치지 않는다.
inline constexpr double AgentRadiusOffsetRatio = 0.1;

// navMesh의 디버그 표시를 올리는 값이다(Docs/Design/Navigation 9.5절). offset이 0이면 올리지
// 않는다.
inline Vec3d DebugLift(const NavMesh& navMesh, double offset) noexcept {
    return offset == 0.0 ? Vec3d()
                         : Vec3d(0.0, 0.0,
                                 offset + static_cast<double>(navMesh.Agent().radius) *
                                              AgentRadiusOffsetRatio);
}

} // namespace rocks::navigation
