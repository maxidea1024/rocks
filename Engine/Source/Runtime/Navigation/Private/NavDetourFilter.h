#pragma once

#include <Navigation/NavAreaTable.h>

#include <DetourNavMeshQuery.h>

#ifndef DT_VIRTUAL_QUERYFILTER
#error                                                                                             \
    "NavDetourFilter overrides dtQueryFilter: Recast ThirdParty.json must define DT_VIRTUAL_QUERYFILTER for every consumer"
#endif

namespace rocks {

struct NavQueryFilter;

namespace navigation {

// Rocks Detour query filter다(Docs/Design/Navigation 3.6절·결정 ND10 — UE FRecastQueryFilter와
// dtQueryFilter 인라인 구현). area마다 이동 비용(거리당 배율)·진입 비용을 쥐고, 통과는 flag와 두
// 비용이 FLT_MAX 미만인지로 본다. 비용은 거리 × 현재 다각형 area 이동 비용 + (다음 다각형 area가
// 다르면 그 area 진입 비용)이다. heuristic 배율에 곱할 가장 낮은 이동 비용 이력(UE
// lowestAreaCost)을 함께 쥔다. 기본 dtQueryFilter 비용 표도 같은 값으로 둔다.
class NavDetourFilter final : public dtQueryFilter {
public:
    // 아무 다각형도 지나지 않는 filter다(Reset 전).
    NavDetourFilter() noexcept;

    // navmesh 기본 filter로 되돌린다(UE FRecastQueryFilter::Reset 뒤 area 등록 — area마다 기본
    // 이동·진입 비용, Null 제외, flag 전부 포함).
    void Reset(const NavAreaTable& areas) noexcept;

    // 이동 비용을 바꾸고 가장 낮은 비용 이력을 줄인다(UE setAreaCost).
    void SetTravelCost(usize area, float cost) noexcept;
    void SetEnteringCost(usize area, float cost) noexcept;
    // area를 지나지 않게 한다(UE SetExcludedArea — 이동 비용 FLT_MAX).
    void Exclude(usize area) noexcept;

    float TravelCost(usize area) const noexcept {
        return travelCost_[area];
    }

    // 질의 heuristic 배율이다(UE getModifiedHeuristicScale — scale × (이력 > 0이면 이력, 아니면
    // 1)).
    float HeuristicScale(float scale) const noexcept;

    bool passFilter(const dtPolyRef ref, const dtMeshTile* tile, const dtPoly* poly) const override;
    float getCost(const float* pa, const float* pb, const dtPolyRef prevRef,
                  const dtMeshTile* prevTile, const dtPoly* prevPoly, const dtPolyRef curRef,
                  const dtMeshTile* curTile, const dtPoly* curPoly, const dtPolyRef nextRef,
                  const dtMeshTile* nextTile, const dtPoly* nextPoly) const override;

private:
    float travelCost_[NavMaxAreas];
    float enteringCost_[NavMaxAreas];
    float lowestTravelCost_ = 1.0f;
};

// 질의 filter 해석 결과다.
enum class NavFilterResolution : uint8 {
    // 기본 filter를 그대로 쓴다(덮어쓰기·flag 바꿈 없음).
    Default,
    // out에 적용했다.
    Applied,
    // 모르는 area 이름 또는 비유한 덮어쓰기 값이다(질의 Invalid).
    Invalid,
};

// 기본 filter에 질의 filter를 적용한다(UE UNavigationQueryFilter::InitializeFilter — 차례로: 제외면
// Exclude, 아니면 이동 비용 max(1, 값)·진입 비용 max(0, 값), 끝에 include·exclude flag). Invalid는
// out을 쓰다 만 상태로 둘 수 있다. 로그는 남기지 않는다(호출자가 navmesh마다 한 번 Warning).
NavFilterResolution ApplyQueryFilter(const NavDetourFilter& base, const NavAreaTable& areas,
                                     const NavQueryFilter& filter, NavDetourFilter& out) noexcept;

} // namespace navigation

} // namespace rocks
