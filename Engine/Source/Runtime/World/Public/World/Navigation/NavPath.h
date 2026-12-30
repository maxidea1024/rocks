#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <World/Navigation/NavPathPoint.h>
#include <World/Navigation/NavPolyRef.h>

namespace rocks {

// 경로 찾기 결과 경로다(Docs/Design/Navigation 3.2절 — UE FNavMeshPath). 점은 string pulling을 거친
// 꺾이는 점이다(시작점·끝점 포함). 통로·agent·빌드 번호는 경로 관찰(6.4절 NV6b)이 쓴다.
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
    // Detour 다각형 통로다(시작 다각형부터 — 부분 경로는 끝점에 가장 가까이 간 다각형까지, 시작점과
    // 끝점이 거의 같으면 비었다). 경로 관찰이 생존을 본다(6.4절 NV6b).
    Array<NavPolyRef> corridor;
    // 이 경로를 찾은 지원 agent 번호다(NavMesh::AgentIndex).
    uint32 agentIndex = 0;
    // 이 경로를 찾은 navmesh 빌드 번호다(NavMesh::BuildSerial — 전체 빌드마다 바뀐다).
    uint64 navMeshBuildSerial = 0;

    // 점 사이 3차원 거리 합(cm)이다.
    double Length() const noexcept;

    // source의 값을 모두 복사한다(할당기는 그대로). 오류: OutOfMemory(이 경로는 점·통로가 빈
    // 상태로 남는다). 자기 자신은 아무것도 하지 않는다.
    // 예: NavPath copy(allocator); if (!copy.TryCopyFrom(found.path)) { ... }
    Result<void> TryCopyFrom(const NavPath& source) noexcept;
};

} // namespace rocks
