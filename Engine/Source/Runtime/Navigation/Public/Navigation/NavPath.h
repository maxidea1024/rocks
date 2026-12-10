#pragma once

#include <Core/Containers/Array.h>
#include <Navigation/NavPathPoint.h>

namespace rocks {

// 경로 찾기 결과 경로다(Docs/Design/Navigation 3.2절 — UE FNavMeshPath). 점은 string pulling을 거친
// 꺾이는 점이다(시작점·끝점 포함). 배열은 Navigation 모듈 할당기를 쓴다. 경로 무효화 통지는
// NV6이다.
struct ROCKS_NAVIGATION_API NavPath {
    NavPath() noexcept;

    Array<NavPathPoint> points;
    // 경로 비용이다: 구간마다 거리 × 구간 시작 다각형의 area 비용(NV1 기본 filter는 모든 area 1).
    double cost = 0.0;
    // 끝점에 닿지 못한 부분 경로인지다(UE FNavigationPath::IsPartial).
    bool partial = false;
    // 이 경로를 찾은 navmesh 판이다(NavMesh::Version).
    uint64 navMeshVersion = 0;

    // 점 사이 3차원 거리 합(cm)이다.
    double Length() const noexcept;
};

} // namespace rocks
