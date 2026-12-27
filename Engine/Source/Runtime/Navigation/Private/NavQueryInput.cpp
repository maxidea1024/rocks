#include "NavQueryInput.h"

#include "NavCoordinates.h"
#include "NavDetourFilter.h"
#include "NavMeshState.h"
#include "NavQueryContext.h"
#include "NavValidation.h"
#include "NavigationLog.h"

#include <Base/NumericLimits.h>
#include <Platform/Atomics.h>
#include <string.h>

namespace rocks::navigation {

Vec3d ModifiedQueryExtent(const NavMesh::State& state, const Optional<Vec3d>& extent) noexcept {
    Vec3d value = extent.HasValue() ? extent.Value() : state.agent.defaultQueryExtent;
    value.z += static_cast<double>(state.generation.verticalDeviationFromGroundCompensation);
    return value;
}

void QueryExtent(const NavMesh::State& state, const Optional<Vec3d>& extent, float* out) noexcept {
    ToRecastExtent(ModifiedQueryExtent(state, extent), out);
}

const NavDetourFilter* ResolveFilter(NavMesh::State& state, NavQueryContext& context,
                                     const NavQueryFilter* filter, const char* query) noexcept {
    if (filter == nullptr) {
        return &state.filter;
    }

    switch (ApplyQueryFilter(state.filter.Costs(), state.areas, *filter, context.queryCosts)) {
    case NavFilterResolution::Default:
        return &state.filter;
    case NavFilterResolution::Applied:
        context.queryFilter.Assign(context.queryCosts);
        return &context.queryFilter;
    case NavFilterResolution::Invalid:
        break;
    }

    if (platform::AtomicExchange(&state.filterWarningLogged, 1u) == 0u) {
        Log::Warning(LogNavigation,
                     "Navmesh {Query} filter rejected: unknown area name or non-finite cost "
                     "override (logged once per navmesh)",
                     StringView(query, strlen(query)));
    }

    return nullptr;
}

bool IsValidPathQuery(const NavPathQuery& query) noexcept {
    return IsFiniteVector(query.start) && IsFiniteVector(query.end) && query.costLimit >= 0.0 &&
           (!query.queryExtent.HasValue() || IsValidExtent(query.queryExtent.Value()));
}

float DetourCostLimit(double costLimit) noexcept {
    constexpr float MaxFloatCost = NumericLimits<float>::Max();
    return costLimit >= static_cast<double>(MaxFloatCost) ? MaxFloatCost
                                                          : static_cast<float>(costLimit);
}

void DetourQueryFailed(const char* query, dtStatus status) noexcept {
    Log::Warning(LogNavigation, "Navmesh {Query} failed (Detour status {Status})",
                 StringView(query, strlen(query)), static_cast<uint32>(status));
}

void EmptyNavMesh(const char* query) noexcept {
    Log::Warning(LogNavigation, "Navmesh {Query} on an empty navmesh",
                 StringView(query, strlen(query)));
}

} // namespace rocks::navigation
