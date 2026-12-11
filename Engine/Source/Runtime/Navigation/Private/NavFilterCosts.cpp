// query filter area 비용 규칙(Docs/Design/Navigation 3.6절 NV3b — UE FRecastQueryFilter·
// InitializeFilter).
#include "NavFilterCosts.h"

#include <Core/Math/MathUtility.h>
#include <World/Navigation/NavFilterArea.generated.h>
#include <World/Navigation/NavQueryFilter.h>

namespace rocks::navigation {

namespace {

// 덮어쓴 이동 비용 하한·진입 비용 하한이다(UE InitializeFilter).
constexpr float NavMinTravelCostOverride = 1.0f;
constexpr float NavMinEnteringCostOverride = 0.0f;

} // namespace

NavFilterCosts::NavFilterCosts() noexcept {
    for (usize area = 0; area < NavMaxAreas; ++area) {
        travelCost_[area] = NavUnwalkableCost;
        enteringCost_[area] = 0.0f;
    }
}

void NavFilterCosts::Reset(const NavAreaTable& areas) noexcept {
    *this = NavFilterCosts();
    Exclude(NavAreaNull);
    for (usize area = 0; area < NavMaxAreas; ++area) {
        if (area == NavAreaNull || !areas.IsDefined(area)) {
            continue;
        }

        SetTravelCost(area, areas.TravelCost(area));
        SetEnteringCost(area, areas.EnteringCost(area));
    }

    SetFlags(NavAllPolyFlags, 0);
}

void NavFilterCosts::SetTravelCost(usize area, float cost) noexcept {
    travelCost_[area] = cost;
    lowestTravelCost_ = math::Min(lowestTravelCost_, cost);
}

void NavFilterCosts::SetEnteringCost(usize area, float cost) noexcept {
    enteringCost_[area] = cost;
}

void NavFilterCosts::Exclude(usize area) noexcept {
    SetTravelCost(area, NavUnwalkableCost);
}

void NavFilterCosts::SetFlags(uint16 include, uint16 exclude) noexcept {
    includeFlags_ = include;
    excludeFlags_ = exclude;
}

float NavFilterCosts::HeuristicScale(float scale) const noexcept {
    return scale * (lowestTravelCost_ > 0.0f ? lowestTravelCost_ : 1.0f);
}

bool NavFilterCosts::operator==(const NavFilterCosts& other) const noexcept {
    if (lowestTravelCost_ != other.lowestTravelCost_ || includeFlags_ != other.includeFlags_ ||
        excludeFlags_ != other.excludeFlags_) {
        return false;
    }

    for (usize area = 0; area < NavMaxAreas; ++area) {
        if (travelCost_[area] != other.travelCost_[area] ||
            enteringCost_[area] != other.enteringCost_[area]) {
            return false;
        }
    }

    return true;
}

bool NavFilterCosts::Passes(uint16 flags, uint8 area) const noexcept {
    return (flags & includeFlags_) != 0 && (flags & excludeFlags_) == 0 &&
           travelCost_[area] < NavUnwalkableCost && enteringCost_[area] < NavUnwalkableCost;
}

float NavFilterCosts::Cost(float distance, uint8 area, int nextArea) const noexcept {
    const float entering = nextArea != NavNoNextArea && nextArea != static_cast<int>(area)
                               ? enteringCost_[static_cast<usize>(nextArea)]
                               : 0.0f;
    return distance * travelCost_[area] + entering;
}

NavFilterResolution ApplyQueryFilter(const NavFilterCosts& base, const NavAreaTable& areas,
                                     const NavQueryFilter& filter, NavFilterCosts& out) noexcept {
    if (filter.areas.IsEmpty() && filter.includeFlags == NavAllPolyFlags &&
        filter.excludeFlags == 0) {
        return NavFilterResolution::Default;
    }

    out = base;
    for (const NavFilterArea& entry : filter.areas) {
        // 이름 없는 항목은 건너뛴다(UE AreaClass 없음 — 에디터에서 막 더한 항목).
        if (entry.area.IsNone()) {
            continue;
        }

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

    out.SetFlags(filter.includeFlags, filter.excludeFlags);
    return NavFilterResolution::Applied;
}

} // namespace rocks::navigation
