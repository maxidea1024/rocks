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
