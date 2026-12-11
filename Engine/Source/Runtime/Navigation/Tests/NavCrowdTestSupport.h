#pragma once

// DetourCrowd 시험 도우미다(Docs/Design/Navigation 7.7절). Recast 헤더를 보므로 BD29 예외 시험 파일
// (FoundationTests.Build.cs GlobalStateDirectSources)만 include한다.
#include "../Private/NavCoordinates.h"
#include "../Private/NavMeshState.h"

#include <DetourCrowd.h>

namespace rocks::test::nav_crowd_test_support {

// crowd 질의의 투영 범위다(cm — Recast 반 크기).
inline constexpr float QueryExtentHorizontal = 50.0f;
inline constexpr float QueryExtentVertical = 250.0f;

// agent 회피 group 기본(UE `ICrowdAgentInterface` — group 1, 모든 group을 피하고 무시하는 group
// 없음)과 회피 범위 배수 1이다.
inline constexpr unsigned int DefaultAvoidanceGroup = 1;
inline constexpr unsigned int DefaultGroupsToAvoid = 0x7fffffff;
inline constexpr unsigned int DefaultGroupsToIgnore = 0;
inline constexpr float DefaultAvoidanceQueryMultiplier = 1.0f;

// 값을 0으로 채우고 회피 group·배수만 UE 기본으로 둔 agent 매개변수다.
inline dtCrowdAgentParams DefaultAgentParams() noexcept {
    dtCrowdAgentParams params{};
    params.avoidanceQueryMultiplier = DefaultAvoidanceQueryMultiplier;
    params.avoidanceGroup = DefaultAvoidanceGroup;
    params.groupsToAvoid = DefaultGroupsToAvoid;
    params.groupsToIgnore = DefaultGroupsToIgnore;
    return params;
}

// dtCrowd를 범위 끝에서 푼다.
struct CrowdHolder {
    dtCrowd* crowd = nullptr;

    CrowdHolder() noexcept : crowd(dtAllocCrowd()) {
    }

    ~CrowdHolder() {
        dtFreeCrowd(crowd);
    }

    CrowdHolder(const CrowdHolder&) = delete;
    CrowdHolder& operator=(const CrowdHolder&) = delete;
};

// Rocks 점을 navmesh에 투영한다(결과는 Recast 좌표).
inline bool Project(const dtCrowd& crowd, const NavMesh::State& state, const dtQueryFilter& filter,
                    const Vec3d& point, dtPolyRef* ref, float* nearest) noexcept {
    float recast[3];
    navigation::ToRecastPoint(point, state.origin, recast);
    const float extent[3] = {QueryExtentHorizontal, QueryExtentVertical, QueryExtentHorizontal};
    const dtStatus status =
        crowd.getNavMeshQuery()->findNearestPoly(recast, extent, &filter, ref, nearest);
    return dtStatusSucceed(status) && *ref != 0;
}

// navmesh 기본 filter의 heuristic 배율이다(crowd 관리자가 넘길 값 — UE getModifiedHeuristicScale).
inline float DefaultHeuristicScale(const NavMesh::State& state) noexcept {
    return state.filter.HeuristicScale(state.generation.heuristicScale);
}

} // namespace rocks::test::nav_crowd_test_support
