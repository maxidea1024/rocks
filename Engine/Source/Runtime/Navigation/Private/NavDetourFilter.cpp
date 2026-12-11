// Rocks Detour query filter(Docs/Design/Navigation 3.6절 NV3b — UE FRecastQueryFilter).
#include "NavDetourFilter.h"

#include <DetourCommon.h>
#include <DetourNavMesh.h>

namespace rocks::navigation {

NavDetourFilter::NavDetourFilter() noexcept {
    Sync();
}

void NavDetourFilter::Reset(const NavAreaTable& areas) noexcept {
    costs_.Reset(areas);
    Sync();
}

void NavDetourFilter::Assign(const NavFilterCosts& costs) noexcept {
    costs_ = costs;
    Sync();
}

void NavDetourFilter::Sync() noexcept {
    for (usize area = 0; area < NavMaxAreas; ++area) {
        setAreaCost(static_cast<int>(area), costs_.TravelCost(area));
    }

    setIncludeFlags(costs_.IncludeFlags());
    setExcludeFlags(costs_.ExcludeFlags());
}

bool NavDetourFilter::passFilter(const dtPolyRef, const dtMeshTile*, const dtPoly* poly) const {
    return costs_.Passes(poly->flags, poly->getArea());
}

float NavDetourFilter::getCost(const float* pa, const float* pb, const dtPolyRef, const dtMeshTile*,
                               const dtPoly*, const dtPolyRef, const dtMeshTile*,
                               const dtPoly* curPoly, const dtPolyRef, const dtMeshTile*,
                               const dtPoly* nextPoly) const {
    return costs_.Cost(dtVdist(pa, pb), curPoly->getArea(),
                       nextPoly != nullptr ? static_cast<int>(nextPoly->getArea()) : NavNoNextArea);
}

} // namespace rocks::navigation
