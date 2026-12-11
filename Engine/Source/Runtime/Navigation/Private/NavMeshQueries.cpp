// NavMesh 동기 질의(Docs/Design/Navigation 3장 — 경로 찾기, 점 투영, raycast, 임의 점, filter).
#include <Navigation/NavMesh.h>

#include "NavCoordinates.h"
#include "NavMeshState.h"
#include "NavValidation.h"
#include "NavigationLog.h"

#include <Core/Math/MathUtility.h>
#include <Base/NumericLimits.h>
#include <string.h>

#include <DetourCommon.h>

namespace rocks {

namespace {

// 시작점·끝점이 같다고 보는 성분 허용치다(UE IsNearlyZero 기본 KINDA_SMALL_NUMBER).
constexpr double NavSamePointTolerance = 1.0e-4;
// 임의 점 질의의 높이 무제한 범위다(UE GetRandomReachablePointInRadius — 높이를 보지 않는다).
constexpr float NavUnlimitedQueryHeight = 1.0e30f;

// 질의 범위(Recast 반 크기)다: 인자가 없으면 agent 기본 범위, 높이에 수직 보정을 더한다(3.1절).
void QueryExtent(const NavMesh::State& state, const Optional<Vec3d>& extent, float* out) noexcept {
    Vec3d value = extent.HasValue() ? extent.Value() : state.agent.defaultQueryExtent;
    value.z += static_cast<double>(state.generation.verticalDeviationFromGroundCompensation);
    navigation::ToRecastExtent(value, out);
}

// Detour 질의 실패를 알린다(내부 오류 — 원인 Warning).
void DetourQueryFailed(const char* query, dtStatus status) noexcept {
    Log::Warning(navigation::LogNavigation, "Navmesh {Query} failed (Detour status {Status})",
                 StringView(query, strlen(query)), static_cast<uint32>(status));
}

void EmptyNavMesh(const char* query) noexcept {
    Log::Warning(navigation::LogNavigation, "Navmesh {Query} on an empty navmesh",
                 StringView(query, strlen(query)));
}

// center를 수평으로 품는 다각형 가운데 다각형 위 가장 가까운 점까지 거리가 가장 짧고 그 거리가
// 높이 범위 안인 것을 고른다(UE findNearestContainingPoly — 3.4절).
class NavContainingPolyQuery final : public dtPolyQuery {
public:
    NavContainingPolyQuery(const dtNavMeshQuery& query, const float* center,
                           float verticalExtent) noexcept
        : query_(query), center_(center), verticalExtent_(verticalExtent) {
    }

    void process(const dtMeshTile*, dtPoly**, dtPolyRef* refs, int count) override {
        for (int i = 0; i < count; ++i) {
            float closest[3];
            bool over = false;
            if (dtStatusFailed(query_.closestPointOnPoly(refs[i], center_, closest, &over)) ||
                !over) {
                continue;
            }

            const float distance = dtVdist(center_, closest);
            if (distance > verticalExtent_) {
                continue;
            }

            if (best_ == 0 || distance < bestDistance_) {
                best_ = refs[i];
                bestDistance_ = distance;
            }
        }
    }

    dtPolyRef Best() const noexcept {
        return best_;
    }

private:
    const dtNavMeshQuery& query_;
    const float* center_;
    float verticalExtent_;
    dtPolyRef best_ = 0;
    float bestDistance_ = 0.0f;
};

// Detour 임의 점 함수는 문맥 없는 함수 포인터를 받으므로 호출 동안만 호출자 난수원을 둔다(4.2절
// NV1c).
thread_local RandomStream* t_navRandom = nullptr;

float NavRandom01() {
    return t_navRandom->NextFloat01();
}

// 질의 filter를 고른다(3.6절): null·덮어쓰기 없음은 기본 filter, 덮어쓰기는 질의 filter 자리에
// 적용한다. 잘못된 filter는 nullptr이고 Warning은 navmesh마다 한 번이다.
const navigation::NavDetourFilter*
ResolveFilter(NavMesh::State& state, const NavQueryFilter* filter, const char* query) noexcept {
    if (filter == nullptr) {
        return &state.filter;
    }

    switch (navigation::ApplyQueryFilter(state.filter.Costs(), state.areas, *filter,
                                         state.queryCosts)) {
    case navigation::NavFilterResolution::Default:
        return &state.filter;
    case navigation::NavFilterResolution::Applied:
        state.queryFilter.Assign(state.queryCosts);
        return &state.queryFilter;
    case navigation::NavFilterResolution::Invalid:
        break;
    }

    if (!state.filterWarningLogged) {
        state.filterWarningLogged = true;
        Log::Warning(navigation::LogNavigation,
                     "Navmesh {Query} filter rejected: unknown area name or non-finite cost "
                     "override (logged once per navmesh)",
                     StringView(query, strlen(query)));
    }

    return nullptr;
}

uint8 PathPointFlags(unsigned char detourFlags) noexcept {
    uint8 flags = 0;
    if ((detourFlags & DT_STRAIGHTPATH_START) != 0) {
        flags |= NavPathPointStart;
    }

    if ((detourFlags & DT_STRAIGHTPATH_END) != 0) {
        flags |= NavPathPointEnd;
    }

    if ((detourFlags & DT_STRAIGHTPATH_OFFMESH_CONNECTION) != 0) {
        flags |= NavPathPointOffMeshLink;
    }

    return flags;
}

} // namespace

NavPathResult NavMesh::FindPath(const NavPathQuery& query) noexcept {
    NavPathResult out(NavigationAllocator());
    if (!navigation::IsFiniteVector(query.start) || !navigation::IsFiniteVector(query.end) ||
        !(query.costLimit >= 0.0) ||
        (query.queryExtent.HasValue() && !navigation::IsValidExtent(query.queryExtent.Value()))) {
        out.result = NavQueryResult::Invalid;
        return out;
    }

    if (!IsValid()) {
        EmptyNavMesh("FindPath");
        out.result = NavQueryResult::Error;
        return out;
    }

    State& state = *state_;
    out.path.navMeshVersion = state.version;

    // 0. 시작점과 끝점이 거의 같으면 끝점 하나짜리 경로다(UE RecastNavMesh.cpp:3870–3884 — filter를
    //    보기 전이다).
    if ((query.end - query.start).IsNearlyZero(NavSamePointTolerance)) {
        if (!out.path.points.TryPushBack(
                NavPathPoint{query.end, InvalidNavPolyRef, NavPathPointStart | NavPathPointEnd})) {
            Log::Warning(navigation::LogNavigation, "Navmesh FindPath ran out of memory");
            out.result = NavQueryResult::Error;
            return out;
        }

        out.result = NavQueryResult::Success;
        return out;
    }

    const navigation::NavDetourFilter* filter = ResolveFilter(state, query.filter, "FindPath");
    if (filter == nullptr) {
        out.result = NavQueryResult::Invalid;
        return out;
    }

    float extent[3];
    QueryExtent(state, query.queryExtent, extent);
    float start[3];
    float end[3];
    navigation::ToRecastPoint(query.start, state.origin, start);
    navigation::ToRecastPoint(query.end, state.origin, end);

    // 1. 시작점 투영. 없으면 Error·startNotNavigable.
    dtPolyRef startRef = 0;
    float startPoint[3];
    dtStatus status = state.query->findNearestPoly(start, extent, filter, &startRef, startPoint);
    if (dtStatusFailed(status)) {
        DetourQueryFailed("FindPath start projection", status);
        out.result = NavQueryResult::Error;
        return out;
    }

    if (startRef == 0) {
        out.result = NavQueryResult::Error;
        out.startNotNavigable = true;
        return out;
    }

    // 2. 끝점 투영. 없으면 requireNavigableEndLocation이면 Fail, 아니면 투영하지 않은 끝점(endRef 0
    // —
    //    Rocks.patch ND4).
    dtPolyRef endRef = 0;
    float endPoint[3];
    status = state.query->findNearestPoly(end, extent, filter, &endRef, endPoint);
    if (dtStatusFailed(status)) {
        DetourQueryFailed("FindPath end projection", status);
        out.result = NavQueryResult::Error;
        return out;
    }

    if (endRef == 0) {
        if (query.requireNavigableEndLocation) {
            out.result = NavQueryResult::Fail;
            return out;
        }

        dtVcopy(endPoint, end);
    }

    // 3. A* 통로.
    // float 범위를 넘는 상한(기본 상한 없음 포함)은 float 최댓값이다(Detour 비용은 float).
    constexpr float MaxFloatCost = NumericLimits<float>::Max();
    const float costLimit = query.costLimit >= static_cast<double>(MaxFloatCost)
                                ? MaxFloatCost
                                : static_cast<float>(query.costLimit);
    // heuristic 배율은 filter의 가장 낮은 이동 비용 이력을 곱한다(UE getModifiedHeuristicScale).
    int corridorCount = 0;
    float corridorCost = 0.0f;
    status = state.query->findPath(startRef, endRef, startPoint, endPoint,
                                   filter->HeuristicScale(state.generation.heuristicScale),
                                   costLimit, filter, state.corridor.Data(), &corridorCount,
                                   static_cast<int>(state.corridor.Size()), &corridorCost);
    if (dtStatusFailed(status) || corridorCount == 0) {
        DetourQueryFailed("FindPath search", status);
        out.result = NavQueryResult::Error;
        return out;
    }

    out.partial = dtStatusDetail(status, DT_PARTIAL_RESULT);
    out.outOfNodes = dtStatusDetail(status, DT_OUT_OF_NODES);
    out.truncated = dtStatusDetail(status, DT_BUFFER_TOO_SMALL);
    out.path.partial = out.partial;
    if (out.partial && !query.allowPartialPaths) {
        out.result = NavQueryResult::Fail;
        return out;
    }

    // 4. 부분 경로의 끝은 마지막 다각형 위 끝점에 가장 가까운 점이다(다각형 하나뿐이면 그 경계 위 —
    //    UE PImplRecastNavMesh.cpp:1347–1354).
    float pathEnd[3];
    dtVcopy(pathEnd, endPoint);
    if (out.partial) {
        const dtPolyRef last = state.corridor[static_cast<usize>(corridorCount - 1)];
        status = corridorCount == 1
                     ? state.query->closestPointOnPolyBoundary(last, endPoint, pathEnd)
                     : state.query->closestPointOnPoly(last, endPoint, pathEnd, nullptr);
        if (dtStatusFailed(status)) {
            DetourQueryFailed("FindPath partial end", status);
            out.result = NavQueryResult::Error;
            return out;
        }
    }

    int pointCount = 0;
    status = state.query->findStraightPath(
        startPoint, pathEnd, state.corridor.Data(), corridorCount, state.straightPoints.Data(),
        state.straightFlags.Data(), state.straightRefs.Data(), &pointCount,
        static_cast<int>(state.straightRefs.Size()));
    if (dtStatusFailed(status) || pointCount == 0) {
        DetourQueryFailed("FindPath string pulling", status);
        out.result = NavQueryResult::Error;
        return out;
    }

    out.truncated = out.truncated || dtStatusDetail(status, DT_BUFFER_TOO_SMALL);
    if (!out.path.points.TryReserve(static_cast<usize>(pointCount))) {
        Log::Warning(navigation::LogNavigation, "Navmesh FindPath ran out of memory");
        out.result = NavQueryResult::Error;
        return out;
    }

    for (int i = 0; i < pointCount; ++i) {
        const usize index = static_cast<usize>(i);
        (void)out.path.points.TryPushBack(NavPathPoint{
            navigation::FromRecastPoint(&state.straightPoints[index * 3], state.origin),
            state.straightRefs[index], PathPointFlags(state.straightFlags[index])});
    }

    // 경로 비용(3.2절): A* 누적 filter 비용(끝 node — 부분 경로는 가장 가까운 node). corridor가
    // 다각형 하나면(같은 다각형, 또는 시작 다각형에서 멈춘 부분 경로) 투영한 시작점과 끝점(끝
    // poly가 없으면 투영하지 않은 끝점)의 직선 거리 × 시작 area 이동 비용이다(UE PostProcessPath
    // PImplRecastNavMesh.cpp:1547–1551 CalcSegmentCostOnPoly).
    out.path.cost = static_cast<double>(corridorCost);
    if (corridorCount == 1) {
        const dtMeshTile* tile = nullptr;
        const dtPoly* poly = nullptr;
        status = state.mesh->getTileAndPolyByRef(startRef, &tile, &poly);
        if (dtStatusFailed(status)) {
            DetourQueryFailed("FindPath path cost", status);
            out.result = NavQueryResult::Error;
            return out;
        }

        const double distance = (navigation::FromRecastPoint(endPoint, state.origin) -
                                 navigation::FromRecastPoint(startPoint, state.origin))
                                    .Length();
        out.path.cost = distance * static_cast<double>(filter->TravelCost(poly->getArea()));
    }

    out.result = NavQueryResult::Success;
    return out;
}

Result<NavLocation> NavMesh::ProjectPoint(const Vec3d& point, const Optional<Vec3d>& extent,
                                          const NavQueryFilter* queryFilter) noexcept {
    if (!navigation::IsFiniteVector(point) ||
        (extent.HasValue() && !navigation::IsValidExtent(extent.Value()))) {
        return Result<NavLocation>::Failure(ErrorCode::InvalidArgument);
    }

    if (!IsValid()) {
        EmptyNavMesh("ProjectPoint");
        return Result<NavLocation>::Failure(ErrorCode::NotReady);
    }

    State& state = *state_;
    const navigation::NavDetourFilter* filter = ResolveFilter(state, queryFilter, "ProjectPoint");
    if (filter == nullptr) {
        return Result<NavLocation>::Failure(ErrorCode::InvalidArgument);
    }

    float queryExtent[3];
    QueryExtent(state, extent, queryExtent);
    float center[3];
    navigation::ToRecastPoint(point, state.origin, center);
    dtPolyRef ref = 0;
    float nearest[3];
    const dtStatus status =
        state.query->findNearestPoly(center, queryExtent, filter, &ref, nearest);
    if (dtStatusFailed(status)) {
        DetourQueryFailed("ProjectPoint", status);
        return Result<NavLocation>::Failure(ErrorCode::NotFound);
    }

    if (ref == 0) {
        return Result<NavLocation>::Failure(ErrorCode::NotFound);
    }

    return Result<NavLocation>::Success(
        NavLocation{navigation::FromRecastPoint(nearest, state.origin), ref});
}

NavRaycastResult NavMesh::Raycast(const Vec3d& start, const Vec3d& end,
                                  const NavQueryFilter* queryFilter) noexcept {
    NavRaycastResult out;
    if (!navigation::IsFiniteVector(start) || !navigation::IsFiniteVector(end)) {
        out.result = NavQueryResult::Invalid;
        return out;
    }

    if (!IsValid()) {
        EmptyNavMesh("Raycast");
        out.result = NavQueryResult::Error;
        return out;
    }

    State& state = *state_;
    const navigation::NavDetourFilter* filter = ResolveFilter(state, queryFilter, "Raycast");
    if (filter == nullptr) {
        out.result = NavQueryResult::Invalid;
        return out;
    }

    float extent[3];
    QueryExtent(state, Optional<Vec3d>(), extent);
    float from[3];
    float to[3];
    navigation::ToRecastPoint(start, state.origin, from);
    navigation::ToRecastPoint(end, state.origin, to);

    NavContainingPolyQuery containing(*state.query, from, extent[1]);
    dtStatus status = state.query->queryPolygons(from, extent, filter, &containing);
    if (dtStatusFailed(status)) {
        DetourQueryFailed("Raycast start search", status);
        out.result = NavQueryResult::Error;
        return out;
    }

    // 시작점을 품는 다각형이 없으면 시작점에서 막힌다(UE hit 시간 0).
    out.result = NavQueryResult::Success;
    if (containing.Best() == 0) {
        out.hit = true;
        out.hitLocation = start;
        return out;
    }

    float hitTime = 0.0f;
    float hitNormal[3];
    int visited = 0;
    status = state.query->raycast(containing.Best(), from, to, filter, &hitTime, hitNormal,
                                  state.corridor.Data(), &visited,
                                  static_cast<int>(state.corridor.Size()));
    if (dtStatusFailed(status)) {
        DetourQueryFailed("Raycast", status);
        out.result = NavQueryResult::Error;
        return out;
    }

    if (hitTime <= 1.0f) {
        // 3차원 선분 보간(UE와 같다).
        out.hit = true;
        out.hitLocation = start + (end - start) * static_cast<double>(hitTime);
    } else {
        out.hitLocation = end;
    }

    if (!dtStatusDetail(status, DT_BUFFER_TOO_SMALL)) {
        out.hitPoly =
            visited > 0 ? state.corridor[static_cast<usize>(visited - 1)] : containing.Best();
        return out;
    }

    // 지난 다각형이 buffer에 다 담기지 않았으면 마지막 칸은 멈춘 다각형이 아니므로 멈춘 점을 품는
    // 다각형을 다시 찾는다.
    float stop[3];
    navigation::ToRecastPoint(out.hitLocation, state.origin, stop);
    NavContainingPolyQuery stopped(*state.query, stop, extent[1]);
    status = state.query->queryPolygons(stop, extent, filter, &stopped);
    if (dtStatusFailed(status)) {
        DetourQueryFailed("Raycast stop search", status);
        out.result = NavQueryResult::Error;
        return out;
    }

    out.hitPoly = stopped.Best();
    return out;
}

Result<NavLocation>
NavMesh::RandomReachablePointInRadius(const Vec3d& origin, double radius, RandomStream& random,
                                      const NavQueryFilter* queryFilter) noexcept {
    if (!navigation::IsFiniteVector(origin) || !math::IsFinite(radius) || radius < 0.0) {
        return Result<NavLocation>::Failure(ErrorCode::InvalidArgument);
    }

    if (!IsValid()) {
        EmptyNavMesh("RandomReachablePointInRadius");
        return Result<NavLocation>::Failure(ErrorCode::NotReady);
    }

    State& state = *state_;
    const navigation::NavDetourFilter* filter =
        ResolveFilter(state, queryFilter, "RandomReachablePointInRadius");
    if (filter == nullptr) {
        return Result<NavLocation>::Failure(ErrorCode::InvalidArgument);
    }

    float extent[3];
    navigation::ToRecastExtent(state.agent.defaultQueryExtent, extent);
    extent[1] = NavUnlimitedQueryHeight;
    float center[3];
    navigation::ToRecastPoint(origin, state.origin, center);
    dtPolyRef originRef = 0;
    float projected[3];
    dtStatus status = state.query->findNearestPoly(center, extent, filter, &originRef, projected);
    if (dtStatusFailed(status)) {
        DetourQueryFailed("RandomReachablePointInRadius start search", status);
        return Result<NavLocation>::Failure(ErrorCode::NotFound);
    }

    if (originRef == 0) {
        return Result<NavLocation>::Failure(ErrorCode::NotFound);
    }

    RandomStream* previous = t_navRandom;
    t_navRandom = &random;
    dtPolyRef randomRef = 0;
    float point[3];
    status = state.query->findRandomPointAroundCircle(originRef, center, static_cast<float>(radius),
                                                      filter, NavRandom01, &randomRef, point);
    t_navRandom = previous;
    if (dtStatusFailed(status)) {
        DetourQueryFailed("RandomReachablePointInRadius", status);
        return Result<NavLocation>::Failure(ErrorCode::NotFound);
    }

    if (randomRef == 0) {
        return Result<NavLocation>::Failure(ErrorCode::NotFound);
    }

    return Result<NavLocation>::Success(
        NavLocation{navigation::FromRecastPoint(point, state.origin), randomRef});
}

} // namespace rocks
