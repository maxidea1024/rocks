#pragma once

#include "NavFilterCosts.h"

#include <DetourNavMeshQuery.h>

#ifndef DT_VIRTUAL_QUERYFILTER
#error                                                                                             \
    "NavDetourFilter overrides dtQueryFilter: Recast ThirdParty.json must define DT_VIRTUAL_QUERYFILTER for every consumer"
#endif

namespace rocks::navigation {

// Rocks Detour query filter다(Docs/Design/Navigation 3.6절·결정 ND10). 통과·비용은 NavFilterCosts
// 규칙이고, 기본 dtQueryFilter 비용 표·flag도 같은 값으로 둔다.
class NavDetourFilter final : public dtQueryFilter {
public:
    // 아무 다각형도 지나지 않는 filter다(Reset 전).
    NavDetourFilter() noexcept;

    // navmesh 기본 filter로 되돌린다(NavFilterCosts::Reset).
    void Reset(const NavAreaTable& areas) noexcept;
    // 비용·flag를 통째로 바꾼다(질의 filter 적용 결과).
    void Assign(const NavFilterCosts& costs) noexcept;

    const NavFilterCosts& Costs() const noexcept {
        return costs_;
    }

    float TravelCost(usize area) const noexcept {
        return costs_.TravelCost(area);
    }

    float HeuristicScale(float scale) const noexcept {
        return costs_.HeuristicScale(scale);
    }

    bool passFilter(const dtPolyRef ref, const dtMeshTile* tile, const dtPoly* poly) const override;
    float getCost(const float* pa, const float* pb, const dtPolyRef prevRef,
                  const dtMeshTile* prevTile, const dtPoly* prevPoly, const dtPolyRef curRef,
                  const dtMeshTile* curTile, const dtPoly* curPoly, const dtPolyRef nextRef,
                  const dtMeshTile* nextTile, const dtPoly* nextPoly) const override;

private:
    // 기본 dtQueryFilter 비용 표·flag를 costs_에 맞춘다.
    void Sync() noexcept;

    NavFilterCosts costs_;
};

} // namespace rocks::navigation
