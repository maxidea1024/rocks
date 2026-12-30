#pragma once

#include <Core/Math/Vector3.h>
#include <World/Navigation/NavPolyRef.h>

namespace rocks {

// 경로 거리 검색이 닿은 다각형 하나다(Docs/Design/Navigation 3.7.2절 — UE
// FRecastDebugPathfindingNode의 EQS가 읽는 몫).
struct NavPathingDistanceNode {
    // 다각형이다.
    NavPolyRef poly = InvalidNavPolyRef;
    // node 위치다(시작 node는 origin, 나머지는 들어온 portal 가운데).
    Vec3d position{};
    // origin에서 node 위치까지 portal 가운데를 잇는 거리(cm)다(UE TotalCost — area 비용이 아니다).
    // 펼치지 않은 node는 거절된 가장 작은 거리다.
    double distance = 0.0;
    // 검색 거리 안이라 한 번이라도 열렸는지다(거짓이면 portal만 원에 닿았다).
    bool expanded = false;
};

} // namespace rocks
