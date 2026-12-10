// Rocks Detour query filter(Docs/Design/Navigation 3.6절 NV3b — UE FRecastQueryFilter).
#include "NavDetourFilter.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <World/Navigation/NavQueryFilter.h>

#include <DetourCommon.h>
#include <DetourNavMesh.h>

namespace rocks::navigation {

namespace {

// 지나지 않는 비용이다(UE DT_UNWALKABLE_POLY_COST).
constexpr float NavUnwalkableCost = NumericLimits<float>::Max();
// 덮어쓴 이동 비용 하한·진입 비용 하한이다(UE InitializeFilter).
constexpr float NavMinTravelCostOverride = 1.0f;
constexpr float NavMinEnteringCostOverride = 0.0f;

} // namespace

NavDetourFilter::NavDetourFilter() noexcept {
    for (usize area = 0; area < NavMaxAreas; ++area) {
        travelCost_[area] = NavUnwalkableCost;
        enteringCost_[area] = 0.0f;
        setAreaCost(static_cast<int>(area), NavUnwalkableCost);
    }
}

void NavDetourFilter::Reset(const NavAreaTable& areas) noexcept {
    lowestTravelCost_ = 1.0f;
    for (usize area = 0; area < NavMaxAreas; ++area) {
        travelCost_[area] = NavUnwalkableCost;
        enteringCost_[area] = 0.0f;
        setAreaCost(static_cast<int>(area), NavUnwalkableCost);
    }

    Exclude(NavAreaNull);
    for (usize area = 0; area < NavMaxAreas; ++area) {
        if (area == NavAreaNull || !areas.IsDefined(area)) {
            continue;
        }

        SetTravelCost(area, areas.TravelCost(area));
        SetEnteringCost(area, areas.EnteringCost(area));
    }

    setIncludeFlags(NavAllPolyFlags);
    setExcludeFlags(0);
}

void NavDetourFilter::SetTravelCost(usize area, float cost) noexcept {
    travelCost_[area] = cost;
    setAreaCost(static_cast<int>(area), cost);
    lowestTravelCost_ = math::Min(lowestTravelCost_, cost);
}

void NavDetourFilter::SetEnteringCost(usize area, float cost) noexcept {
    enteringCost_[area] = cost;
}

void NavDetourFilter::Exclude(usize area) noexcept {
    SetTravelCost(area, NavUnwalkableCost);
}

float NavDetourFilter::HeuristicScale(float scale) const noexcept {
    return scale * (lowestTravelCost_ > 0.0f ? lowestTravelCost_ : 1.0f);
}

bool NavDetourFilter::passFilter(const dtPolyRef, const dtMeshTile*, const dtPoly* poly) const {
    const unsigned char area = poly->getArea();
    return (poly->flags & getIncludeFlags()) != 0 && (poly->flags & getExcludeFlags()) == 0 &&
           travelCost_[area] < NavUnwalkableCost && enteringCost_[area] < NavUnwalkableCost;
}

float NavDetourFilter::getCost(const float* pa, const float* pb, const dtPolyRef, const dtMeshTile*,
                               const dtPoly*, const dtPolyRef, const dtMeshTile*,
                               const dtPoly* curPoly, const dtPolyRef, const dtMeshTile*,
                               const dtPoly* nextPoly) const {
    const unsigned char area = curPoly->getArea();
    const float entering = nextPoly != nullptr && nextPoly->getArea() != area
                               ? enteringCost_[nextPoly->getArea()]
                               : 0.0f;
    return dtVdist(pa, pb) * travelCost_[area] + entering;
}

NavFilterResolution ApplyQueryFilter(const NavDetourFilter& base, const NavAreaTable& areas,
                                     const NavQueryFilter& filter, NavDetourFilter& out) noexcept {
    if (filter.areas.IsEmpty() && filter.includeFlags == NavAllPolyFlags &&
        filter.excludeFlags == 0) {
        return NavFilterResolution::Default;
    }

    out = base;
    for (const NavFilterArea& entry : filter.areas) {
        const int area = areas.Find(entry.area);
        if (area < 0 || (entry.overrideTravelCost && !math::IsFinite(entry.travelCostOverride)) ||
            (entry.overrideEnteringCost && !math::IsFinite(entry.enteringCostOverride))) {
            return NavFilterResolution::Invalid;
        }

        const usize number = static_cast<usize>(area);
        if (entry.excluded) {
            out.Exclude(number);
            continue;
        }

        if (entry.overrideTravelCost) {
            out.SetTravelCost(number,
                              math::Max(NavMinTravelCostOverride, entry.travelCostOverride));
        }

        if (entry.overrideEnteringCost) {
            out.SetEnteringCost(number,
                                math::Max(NavMinEnteringCostOverride, entry.enteringCostOverride));
        }
    }

    out.setIncludeFlags(filter.includeFlags);
    out.setExcludeFlags(filter.excludeFlags);
    return NavFilterResolution::Applied;
}

} // namespace rocks::navigation
