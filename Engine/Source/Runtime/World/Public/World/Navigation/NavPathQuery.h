#pragma once

#include <Base/NumericLimits.h>
#include <Core/Math/Vector3.h>
#include <Core/Optional.h>

namespace rocks {

struct NavQueryFilter;

// 비용 상한 기본값이다(상한 없음 — UE TNumericLimits<FVector::FReal>::Max).
inline constexpr double UnlimitedNavPathCost = NumericLimits<double>::Max();

// 경로 찾기 입력이다(Docs/Design/Navigation 3.2절 — UE FPathFindingQueryData). 위치는 Rocks 월드
// 좌표(cm)다.
//
// 사용 예:
//   NavPathQuery query;
//   query.start = pawnLocation;
//   query.end = targetLocation;
//   query.allowPartialPaths = false;
//   NavPathResult result = navMesh.FindPath(query);
struct NavPathQuery {
    Vec3d start{};
    Vec3d end{};
    // 질의 filter다(3.6절 — null이면 navmesh 기본 filter). 질의 동안 살아 있어야 한다.
    const NavQueryFilter* filter = nullptr;
    // 이 비용(거리 × area 비용)을 넘는 다각형은 펼치지 않는다. 0 이상.
    double costLimit = UnlimitedNavPathCost;
    // 끝점에 닿지 못할 때 가장 가까이 간 부분 경로를 돌려줄지다(거짓이면 Fail).
    bool allowPartialPaths = true;
    // 끝점이 navmesh 밖이면 Fail인지다. 거짓이면 투영하지 않은 끝점 쪽으로 갈 수 있는 데까지 간다.
    bool requireNavigableEndLocation = true;
    // 시작점·끝점을 navmesh에 투영할 반 크기 상자(cm)다. 없으면 agent defaultQueryExtent. 어느
    // 쪽이든 높이(Z)에 verticalDeviationFromGroundCompensation을 더한다. 성분 0 이상.
    Optional<Vec3d> queryExtent;
    // 참이면 꺾이는 점(string pulling)을 만들지 않는다(UE ERecastPathFlags::SkipStringPulling —
    // Docs/Design/Navigation 3.2절): 점은 투영한 시작점·끝점 둘이고 통로·비용·부분 경로 표지는
    // 그대로다. crowd 따라가기가 통로를 조각으로 따를 때 쓴다.
    bool skipStringPulling = false;
};

} // namespace rocks
