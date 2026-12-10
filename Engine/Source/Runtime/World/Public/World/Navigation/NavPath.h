#pragma once

#include <Core/Containers/Array.h>
#include <World/Navigation/NavPathPoint.h>

namespace rocks {

// 경로 찾기 결과 경로다(Docs/Design/Navigation 3.2절 — UE FNavMeshPath). 점은 string pulling을 거친
// 꺾이는 점이다(시작점·끝점 포함). 경로 무효화 통지는 NV6이다.
//
// 할당기(4.6절 NV2a): 질의 구현이 Navigation 모듈의 프로세스 수명 할당기로 만든다. 결과를 멤버로
// 쥐는 쪽은 Optional<NavPath>에 이동해 넣는다(할당기를 넘기지 않는다).
struct ROCKS_WORLD_API NavPath {
    explicit NavPath(Allocator& allocator) noexcept;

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
