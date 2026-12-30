#pragma once

#include <Core/Math/Vector3.h>
#include <World/Navigation/NavLocation.h>

namespace rocks {

// batch 투영 항목 하나다(Docs/Design/Navigation 3.7절 ND52 — UE FNavigationProjectionWork).
// NavigationSystem::BatchProjectPoints가 projected·location을 쓴다(projected가 거짓이면 location은
// 쓰지 않는다).
//
// 사용 예:
//   NavProjectionWork work[2];
//   work[0].point = a;
//   work[1].point = b;
//   if (navigation->BatchProjectPoints(Span<NavProjectionWork>(work, 2), {}, agent) &&
//       work[0].projected) { use(work[0].location); }
struct NavProjectionWork {
    // 투영할 점이다.
    Vec3d point{};
    // 투영한 자리와 다각형이다(projected일 때만 뜻이 있다).
    NavLocation location{};
    // 범위 안 다각형에 투영했는지다.
    bool projected = false;
};

} // namespace rocks
