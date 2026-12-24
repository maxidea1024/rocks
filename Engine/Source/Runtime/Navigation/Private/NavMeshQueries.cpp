// NavMesh 동기 질의(Docs/Design/Navigation 3장 — 경로 찾기, 점 투영, raycast, 임의 점, filter).
#include <Navigation/NavMesh.h>

#include "NavBoundsTiles.h"
#include "NavCoordinates.h"
#include "NavMeshAsyncQuery.h"
#include "NavMeshState.h"
#include "NavValidation.h"
#include "NavigationLog.h"

#include <Core/Math/MathUtility.h>
#include <Base/NumericLimits.h>
#include <Platform/Atomics.h>
#include <string.h>

#include <DetourCommon.h>
#include <DetourNode.h>

namespace rocks {

namespace {

// 시작점·끝점이 같다고 보는 성분 허용치다(UE IsNearlyZero 기본 KINDA_SMALL_NUMBER).
constexpr double NavSamePointTolerance = 1.0e-4;
// 임의 점 질의의 높이 무제한 범위다(UE GetRandomReachablePointInRadius — 높이를 보지 않는다).
constexpr float NavUnlimitedQueryHeight = 1.0e30f;
// 여러 높이 투영이 받는 다각형 수 상한이다(UE ProjectPointMulti MaxHitPolys).
constexpr int NavMultiProjectionMaxPolys = 256;

// 질의 범위(월드 반 크기)다: 인자가 없으면 agent 기본 범위, 높이에 수직 보정을 더한다(3.1절 — UE
// GetModifiedQueryExtent).
Vec3d ModifiedQueryExtent(const NavMesh::State& state, const Optional<Vec3d>& extent) noexcept {
    Vec3d value = extent.HasValue() ? extent.Value() : state.agent.defaultQueryExtent;
    value.z += static_cast<double>(state.generation.verticalDeviationFromGroundCompensation);
    return value;
}

// 질의 범위(Recast 반 크기)다.
void QueryExtent(const NavMesh::State& state, const Optional<Vec3d>& extent, float* out) noexcept {
    navigation::ToRecastExtent(ModifiedQueryExtent(state, extent), out);
}

// 투영 점이 범위 상자 안인지다(3.3절 — Detour BV 질의는 상자 밖 다각형을 낼 수 있어 UE
// ProjectPointToNavMesh도 마지막에 이렇게 거른다).
bool WithinQueryExtent(const Vec3d& projected, const Vec3d& point, const Vec3d& extent) noexcept {
    const Vec3d delta = projected - point;
    return math::Abs(delta.x) <= extent.x && math::Abs(delta.y) <= extent.y &&
           math::Abs(delta.z) <= extent.z;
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

// Detour 통로의 앞 count개를 결과 통로에 붙인다. dtPolyRef와 NavPolyRef는 크기만 같고 플랫폼에
// 따라 다른 타입이라(Android의 uint64_t는 unsigned long) 하나씩 옮긴다. 할당 실패면 false다.
bool AppendCorridor(const Array<dtPolyRef>& corridor, usize count,
                    Array<NavPolyRef>& out) noexcept {
    auto added = out.TryAppendUninitialized(count);
    if (!added) {
        return false;
    }

    for (usize index = 0; index < count; ++index) {
        added.Value()[index] = static_cast<NavPolyRef>(corridor[index]);
    }

    return true;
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
// 덮어쓰기는 질의 문맥의 filter 자리에 적용한다(6.5절 — 문맥마다 따로).
const navigation::NavDetourFilter* ResolveFilter(NavMesh::State& state,
                                                 navigation::NavQueryContext& context,
                                                 const NavQueryFilter* filter,
                                                 const char* query) noexcept {
    if (filter == nullptr) {
        return &state.filter;
    }

    switch (navigation::ApplyQueryFilter(state.filter.Costs(), state.areas, *filter,
                                         context.queryCosts)) {
    case navigation::NavFilterResolution::Default:
        return &state.filter;
    case navigation::NavFilterResolution::Applied:
        context.queryFilter.Assign(context.queryCosts);
        return &context.queryFilter;
    case navigation::NavFilterResolution::Invalid:
        break;
    }

    if (platform::AtomicExchange(&state.filterWarningLogged, 1u) == 0u) {
        Log::Warning(navigation::LogNavigation,
                     "Navmesh {Query} filter rejected: unknown area name or non-finite cost "
                     "override (logged once per navmesh)",
                     StringView(query, strlen(query)));
    }

    return nullptr;
}

// Detour 바깥 변 쪽 번호(neis & 0xff — 0–7)마다 이웃 tile 좌표의 차이다(dtNavMesh
// getNeighbourTilesAt과 같은 표).
constexpr int32 NavSideCount = 8;
constexpr int32 NavSideStepX[NavSideCount] = {1, 1, 0, -1, -1, -1, 0, 1};
constexpr int32 NavSideStepY[NavSideCount] = {0, 1, 1, 1, 0, -1, -1, -1};
// 바깥 변 neis의 쪽 번호 bit다.
constexpr unsigned short NavSideMask = 0xff;

// point(Recast — navmesh 원점 상대)가 든 tile이 미상주인지다(5.7절).
bool PointTileUnloaded(const NavMesh::State& state, const float* point) noexcept {
    if (state.unloadedTiles.IsEmpty()) {
        return false;
    }

    int x = 0;
    int y = 0;
    state.mesh->calcTileLoc(point, &x, &y);
    return state.unloadedTiles.Contains(
        navigation::TileKeyOf(NavTileCoord{static_cast<int32>(x), static_cast<int32>(y)}));
}

// poly의 edge 변이 link 없는 바깥 변이고 그 너머 tile이 미상주인지다(5.7절).
bool EdgeFacesUnloaded(const NavMesh::State& state, const dtMeshTile& tile, const dtPoly& poly,
                       int edge) noexcept {
    const unsigned short nei = poly.neis[edge];
    if ((nei & DT_EXT_LINK) == 0) {
        return false;
    }

    for (unsigned int link = poly.firstLink; link != DT_NULL_LINK; link = tile.links[link].next) {
        if (tile.links[link].edge == static_cast<unsigned char>(edge)) {
            return false;
        }
    }

    const int32 side = static_cast<int32>(nei & NavSideMask);
    if (side >= NavSideCount) {
        return false;
    }

    const NavTileCoord beyond{static_cast<int32>(tile.header->x) + NavSideStepX[side],
                              static_cast<int32>(tile.header->y) + NavSideStepY[side]};
    return state.unloadedTiles.Contains(navigation::TileKeyOf(beyond));
}

// 방금 끝난 경로 검색이 닿은 node(열림·닫힘 — node pool 안만) 다각형 가운데 미상주 tile로 이어지는
// 바깥 변이 있는지다(5.7절). node가 모자라 끝난 검색은 경계 근처 다각형이 열린 채 남을 수 있다.
bool SearchTouchesUnloaded(const NavMesh::State& state, const dtNavMeshQuery& query) noexcept {
    if (state.unloadedTiles.IsEmpty()) {
        return false;
    }

    const dtNodePool* pool = query.getNodePool();
    const int count = pool->getNodeCount();
    for (int index = 1; index <= count; ++index) {
        const dtNode* node = pool->getNodeAtIdx(static_cast<unsigned int>(index));
        if (node == nullptr || (node->flags & (DT_NODE_OPEN | DT_NODE_CLOSED)) == 0) {
            continue;
        }

        const dtMeshTile* tile = nullptr;
        const dtPoly* poly = nullptr;
        if (dtStatusFailed(state.mesh->getTileAndPolyByRef(node->id, &tile, &poly)) ||
            poly->getType() != DT_POLYTYPE_GROUND) {
            continue;
        }

        for (int edge = 0; edge < static_cast<int>(poly->vertCount); ++edge) {
            if (EdgeFacesUnloaded(state, *tile, *poly, edge)) {
                return true;
            }
        }
    }

    return false;
}

// from→to 선분이 ref 다각형을 나가는 변(Detour raycast와 같은 계산)이 미상주 tile로 이어지는지다.
bool ExitFacesUnloaded(const NavMesh::State& state, dtPolyRef ref, const float* from,
                       const float* to) noexcept {
    if (state.unloadedTiles.IsEmpty()) {
        return false;
    }

    const dtMeshTile* tile = nullptr;
    const dtPoly* poly = nullptr;
    if (dtStatusFailed(state.mesh->getTileAndPolyByRef(ref, &tile, &poly)) ||
        poly->getType() != DT_POLYTYPE_GROUND) {
        return false;
    }

    float verts[DT_VERTS_PER_POLYGON * 3];
    const int vertCount = static_cast<int>(poly->vertCount);
    for (int i = 0; i < vertCount; ++i) {
        dtVcopy(&verts[i * 3], &tile->verts[poly->verts[i] * 3]);
    }

    float tmin = 0.0f;
    float tmax = 0.0f;
    int segMin = -1;
    int segMax = -1;
    if (!dtIntersectSegmentPoly2D(from, to, verts, vertCount, tmin, tmax, segMin, segMax) ||
        segMax < 0) {
        return false;
    }

    return EdgeFacesUnloaded(state, *tile, *poly, segMax);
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

namespace {

// 경로 찾기 본문이다(3.2절). 문맥은 부르는 스레드의 것이다(게임 스레드 문맥이나 비동기 작업 문맥 —
// 6.5절 NV6c). navState가 null이면 빈 navmesh다.
NavPathResult FindPathIn(NavMesh::State* navState, navigation::NavQueryContext* queryContext,
                         const NavPathQuery& query) noexcept {
    NavPathResult out(NavigationAllocator());
    if (!navigation::IsFiniteVector(query.start) || !navigation::IsFiniteVector(query.end) ||
        !(query.costLimit >= 0.0) ||
        (query.queryExtent.HasValue() && !navigation::IsValidExtent(query.queryExtent.Value()))) {
        out.result = NavQueryResult::Invalid;
        return out;
    }

    if (navState == nullptr) {
        EmptyNavMesh("FindPath");
        out.result = NavQueryResult::Error;
        return out;
    }

    if (queryContext == nullptr) {
        Log::Warning(navigation::LogNavigation,
                     "Navmesh FindPath has no async query context; the request fails");
        out.result = NavQueryResult::Error;
        return out;
    }

    NavMesh::State& state = *navState;
    navigation::NavQueryContext& context = *queryContext;
    out.path.navMeshVersion = state.version;
    out.path.agentIndex = state.agentIndex;
    out.path.navMeshBuildSerial = state.buildSerial;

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

    const navigation::NavDetourFilter* filter =
        ResolveFilter(state, context, query.filter, "FindPath");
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
    dtStatus status = context.query->findNearestPoly(start, extent, filter, &startRef, startPoint);
    if (dtStatusFailed(status)) {
        DetourQueryFailed("FindPath start projection", status);
        out.result = NavQueryResult::Error;
        return out;
    }

    // 미상주 tile이면 찾지 못한 것(Fail)이고 다시 올리면 될 수 있다(5.7절).
    if (startRef == 0) {
        out.startNotNavigable = true;
        out.needsStreaming = PointTileUnloaded(state, start);
        out.result = out.needsStreaming ? NavQueryResult::Fail : NavQueryResult::Error;
        return out;
    }

    // 2. 끝점 투영. 없으면 requireNavigableEndLocation이면 Fail, 아니면 투영하지 않은 끝점(endRef 0
    // —
    //    Rocks.patch ND4).
    dtPolyRef endRef = 0;
    float endPoint[3];
    status = context.query->findNearestPoly(end, extent, filter, &endRef, endPoint);
    if (dtStatusFailed(status)) {
        DetourQueryFailed("FindPath end projection", status);
        out.result = NavQueryResult::Error;
        return out;
    }

    if (endRef == 0) {
        out.needsStreaming = PointTileUnloaded(state, end);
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
    status = context.query->findPath(startRef, endRef, startPoint, endPoint,
                                     filter->HeuristicScale(state.generation.heuristicScale),
                                     costLimit, filter, context.corridor.Data(), &corridorCount,
                                     static_cast<int>(context.corridor.Size()), &corridorCost);
    if (dtStatusFailed(status) || corridorCount == 0) {
        DetourQueryFailed("FindPath search", status);
        out.result = NavQueryResult::Error;
        return out;
    }

    out.partial = dtStatusDetail(status, DT_PARTIAL_RESULT);
    out.outOfNodes = dtStatusDetail(status, DT_OUT_OF_NODES);
    out.truncated = dtStatusDetail(status, DT_BUFFER_TOO_SMALL);
    out.path.partial = out.partial;
    // 부분 경로면 검색이 미상주 tile 경계에 막혔는지 본다(5.7절 — 실패·부분 경로일 때만 비용).
    if (out.partial && !out.needsStreaming) {
        out.needsStreaming = SearchTouchesUnloaded(state, *context.query);
    }

    if (out.partial && !query.allowPartialPaths) {
        out.result = NavQueryResult::Fail;
        return out;
    }

    // SkipStringPulling 갈래(3.2절 개정 91 — UE PImplRecastNavMesh.cpp:1613–1617): 점은 투영한
    // 시작점과 끝점(끝 poly가 없으면 투영하지 않은 끝점) 둘이고 통로는 그대로다.
    if (query.skipStringPulling) {
        if (!out.path.points.TryReserve(2) ||
            !AppendCorridor(context.corridor, static_cast<usize>(corridorCount),
                            out.path.corridor)) {
            Log::Warning(navigation::LogNavigation, "Navmesh FindPath ran out of memory");
            out.result = NavQueryResult::Error;
            return out;
        }

        (void)out.path.points.TryPushBack(
            NavPathPoint{navigation::FromRecastPoint(startPoint, state.origin), startRef,
                         NavPathPointStart, NavLinkId{}});
        (void)out.path.points.TryPushBack(
            NavPathPoint{navigation::FromRecastPoint(endPoint, state.origin), endRef,
                         NavPathPointEnd, NavLinkId{}});
    } else {
        // 4. 부분 경로의 끝은 마지막 다각형 위 끝점에 가장 가까운 점이다(다각형 하나뿐이면 그
        // 경계 위 — UE PImplRecastNavMesh.cpp:1347–1354).
        float pathEnd[3];
        dtVcopy(pathEnd, endPoint);
        if (out.partial) {
            const dtPolyRef last = context.corridor[static_cast<usize>(corridorCount - 1)];
            status = corridorCount == 1
                         ? context.query->closestPointOnPolyBoundary(last, endPoint, pathEnd)
                         : context.query->closestPointOnPoly(last, endPoint, pathEnd, nullptr);
            if (dtStatusFailed(status)) {
                DetourQueryFailed("FindPath partial end", status);
                out.result = NavQueryResult::Error;
                return out;
            }
        }

        int pointCount = 0;
        status = context.query->findStraightPath(startPoint, pathEnd, context.corridor.Data(),
                                                 corridorCount, context.straightPoints.Data(),
                                                 context.straightFlags.Data(),
                                                 context.straightRefs.Data(), &pointCount,
                                                 static_cast<int>(context.straightRefs.Size()));
        if (dtStatusFailed(status) || pointCount == 0) {
            DetourQueryFailed("FindPath string pulling", status);
            out.result = NavQueryResult::Error;
            return out;
        }

        out.truncated = out.truncated || dtStatusDetail(status, DT_BUFFER_TOO_SMALL);
        if (!out.path.points.TryReserve(static_cast<usize>(pointCount)) ||
            !AppendCorridor(context.corridor, static_cast<usize>(corridorCount),
                            out.path.corridor)) {
            Log::Warning(navigation::LogNavigation, "Navmesh FindPath ran out of memory");
            out.result = NavQueryResult::Error;
            return out;
        }

        for (int i = 0; i < pointCount; ++i) {
            const usize index = static_cast<usize>(i);
            // off-mesh 점은 그 연결의 userId를 link id로 둔다(6.11절 ND50 — UE
            // PImplRecastNavMesh.cpp:1684 CustomNavLinkId).
            NavLinkId customLinkId;
            if ((context.straightFlags[index] & DT_STRAIGHTPATH_OFFMESH_CONNECTION) != 0) {
                if (const dtOffMeshConnection* connection =
                        state.mesh->getOffMeshConnectionByRef(context.straightRefs[index])) {
                    customLinkId = NavLinkId{connection->userId};
                }
            }

            (void)out.path.points.TryPushBack(NavPathPoint{
                navigation::FromRecastPoint(&context.straightPoints[index * 3], state.origin),
                context.straightRefs[index], PathPointFlags(context.straightFlags[index]),
                customLinkId});
        }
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

} // namespace

NavPathResult NavMesh::FindPath(const NavPathQuery& query) noexcept {
    State* const state = state_.Get();
    return FindPathIn(state, state != nullptr ? &state->context : nullptr, query);
}

namespace navigation {

bool EnsureAsyncQueryContext(NavMesh& navMesh) noexcept {
    NavMesh::State* const state = NavMeshInternal::MutableStateOf(navMesh);
    if (state == nullptr || state->asyncContext) {
        return true;
    }

    auto made = UniquePtr<NavQueryContext>::TryMake(NavigationAllocator());
    if (!made || !made.Value()->Initialize(state->mesh, state->generation.maxSearchNodes)) {
        return false;
    }

    state->asyncContext = Move(made.Value());
    return true;
}

NavPathResult FindPathAsyncContext(NavMesh& navMesh, const NavPathQuery& query) noexcept {
    NavMesh::State* const state = NavMeshInternal::MutableStateOf(navMesh);
    return FindPathIn(state, state != nullptr ? state->asyncContext.Get() : nullptr, query);
}

} // namespace navigation

Result<double> NavMesh::HeuristicScale(const NavQueryFilter* filter) const noexcept {
    if (!IsValid()) {
        return Result<double>::Failure(ErrorCode::NotReady);
    }

    const State& state = *state_;
    const float scale = state.generation.heuristicScale;
    if (filter == nullptr) {
        return Result<double>::Success(
            static_cast<double>(state.filter.Costs().HeuristicScale(scale)));
    }

    navigation::NavFilterCosts costs;
    switch (navigation::ApplyQueryFilter(state.filter.Costs(), state.areas, *filter, costs)) {
    case navigation::NavFilterResolution::Default:
        return Result<double>::Success(
            static_cast<double>(state.filter.Costs().HeuristicScale(scale)));
    case navigation::NavFilterResolution::Applied:
        return Result<double>::Success(static_cast<double>(costs.HeuristicScale(scale)));
    case navigation::NavFilterResolution::Invalid:
        break;
    }

    Log::Warning(navigation::LogNavigation,
                 "Navigation heuristic scale requested with an invalid query filter");
    return Result<double>::Failure(ErrorCode::InvalidArgument);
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
    const navigation::NavDetourFilter* filter =
        ResolveFilter(state, state.context, queryFilter, "ProjectPoint");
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
        state.context.query->findNearestPoly(center, queryExtent, filter, &ref, nearest);
    if (dtStatusFailed(status)) {
        DetourQueryFailed("ProjectPoint", status);
        return Result<NavLocation>::Failure(ErrorCode::NotFound);
    }

    const Vec3d projected = navigation::FromRecastPoint(nearest, state.origin);
    if (ref == 0) {
        return Result<NavLocation>::Failure(ErrorCode::NotFound);
    }

    if (!WithinQueryExtent(projected, point, ModifiedQueryExtent(state, extent))) {
        // UE는 같은 자리에서 visual log를 남긴다(진단용 — 결과는 찾지 못함).
        Log::Debug(navigation::LogNavigation,
                   "Navmesh ProjectPoint dropped a result outside the query box ({X}, {Y}, {Z})",
                   projected.x, projected.y, projected.z);
        return Result<NavLocation>::Failure(ErrorCode::NotFound);
    }

    return Result<NavLocation>::Success(NavLocation{projected, ref});
}

Result<Vec3d> NavMesh::ClosestPointOnPoly(NavPolyRef poly, const Vec3d& point) noexcept {
    if (!navigation::IsFiniteVector(point)) {
        return Result<Vec3d>::Failure(ErrorCode::InvalidArgument);
    }

    if (!IsValid()) {
        return Result<Vec3d>::Failure(ErrorCode::NotReady);
    }

    State& state = *state_;
    float position[3];
    navigation::ToRecastPoint(point, state.origin, position);
    float closest[3];
    if (dtStatusFailed(state.context.query->closestPointOnPoly(poly, position, closest, nullptr))) {
        return Result<Vec3d>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<Vec3d>::Success(navigation::FromRecastPoint(closest, state.origin));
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
    const navigation::NavDetourFilter* filter =
        ResolveFilter(state, state.context, queryFilter, "Raycast");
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

    NavContainingPolyQuery containing(*state.context.query, from, extent[1]);
    dtStatus status = state.context.query->queryPolygons(from, extent, filter, &containing);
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
        out.startNotNavigable = true;
        out.needsStreaming = PointTileUnloaded(state, from);
        return out;
    }

    float hitTime = 0.0f;
    float hitNormal[3];
    int visited = 0;
    status = state.context.query->raycast(containing.Best(), from, to, filter, &hitTime, hitNormal,
                                          state.context.corridor.Data(), &visited,
                                          static_cast<int>(state.context.corridor.Size()));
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

    const bool walkedAll = !dtStatusDetail(status, DT_BUFFER_TOO_SMALL);
    if (walkedAll) {
        out.hitPoly = visited > 0 ? state.context.corridor[static_cast<usize>(visited - 1)]
                                  : containing.Best();
    } else {
        // 지난 다각형이 buffer에 다 담기지 않았으면 마지막 칸은 멈춘 다각형이 아니므로 멈춘 점을
        // 품는 다각형을 다시 찾는다.
        float stop[3];
        navigation::ToRecastPoint(out.hitLocation, state.origin, stop);
        NavContainingPolyQuery stopped(*state.context.query, stop, extent[1]);
        status = state.context.query->queryPolygons(stop, extent, filter, &stopped);
        if (dtStatusFailed(status)) {
            DetourQueryFailed("Raycast stop search", status);
            out.result = NavQueryResult::Error;
            return out;
        }

        out.hitPoly = stopped.Best();
    }

    // 막힌 변 너머가 미상주 tile인지 본다(5.7절). 다시 찾은 다각형은 변 위 점을 품는 이웃일 수 있어
    // 나가는 변이 다르므로 보지 않는다.
    if (out.hit && walkedAll && out.hitPoly != InvalidNavPolyRef) {
        out.needsStreaming = ExitFacesUnloaded(state, out.hitPoly, from, to);
    }

    return out;
}

Result<void> NavMesh::BatchProjectPoints(Span<NavProjectionWork> work,
                                         const Optional<Vec3d>& extent,
                                         const NavQueryFilter* queryFilter) noexcept {
    for (NavProjectionWork& item : work) {
        item.projected = false;
    }

    if (extent.HasValue() && !navigation::IsValidExtent(extent.Value())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!IsValid()) {
        EmptyNavMesh("BatchProjectPoints");
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    State& state = *state_;
    const navigation::NavDetourFilter* filter =
        ResolveFilter(state, state.context, queryFilter, "BatchProjectPoints");
    if (filter == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const Vec3d modified = ModifiedQueryExtent(state, extent);
    const double acceptSquared = modified.LengthSquared();
    float queryExtent[3];
    navigation::ToRecastExtent(modified, queryExtent);
    for (NavProjectionWork& item : work) {
        if (!navigation::IsFiniteVector(item.point)) {
            continue;
        }

        float center[3];
        navigation::ToRecastPoint(item.point, state.origin, center);
        dtPolyRef ref = 0;
        float nearest[3];
        const dtStatus status =
            state.context.query->findNearestPoly(center, queryExtent, filter, &ref, nearest);
        if (dtStatusFailed(status)) {
            DetourQueryFailed("BatchProjectPoints", status);
            continue;
        }

        if (ref == 0) {
            continue;
        }

        // UE batch 투영은 범위 상자 대각의 구로 거른다(단일 투영의 상자 확인과 다르다 — ND52).
        const Vec3d projected = navigation::FromRecastPoint(nearest, state.origin);
        if ((projected - item.point).LengthSquared() <= acceptSquared) {
            item.location = NavLocation{projected, ref};
            item.projected = true;
        }
    }

    return Result<void>::Success();
}

Result<void> NavMesh::ProjectPointMulti(const Vec3d& point, const Vec3d& extent, double minZ,
                                        double maxZ, Array<NavLocation>& out,
                                        const NavQueryFilter* queryFilter) noexcept {
    out.Clear();
    if (!navigation::IsFiniteVector(point) || !navigation::IsValidExtent(extent) ||
        !math::IsFinite(minZ) || !math::IsFinite(maxZ) || minZ > maxZ) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!IsValid()) {
        EmptyNavMesh("ProjectPointMulti");
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    State& state = *state_;
    const navigation::NavDetourFilter* filter =
        ResolveFilter(state, state.context, queryFilter, "ProjectPointMulti");
    if (filter == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 높이는 수직 보정 없이 minZ..maxZ다(UE AdjustedExtent).
    const Vec3d modified = ModifiedQueryExtent(state, extent);
    const Vec3d boxCenter(point.x, point.y, (minZ + maxZ) * 0.5);
    const Vec3d boxExtent(modified.x, modified.y, (maxZ - minZ) * 0.5);
    float center[3];
    navigation::ToRecastPoint(boxCenter, state.origin, center);
    float queryExtent[3];
    navigation::ToRecastExtent(boxExtent, queryExtent);
    dtPolyRef polys[NavMultiProjectionMaxPolys];
    int count = 0;
    const dtStatus status = state.context.query->queryPolygons(center, queryExtent, filter, polys,
                                                               &count, NavMultiProjectionMaxPolys);
    if (dtStatusFailed(status)) {
        DetourQueryFailed("ProjectPointMulti", status);
        return Result<void>::Success();
    }

    const dtNavMesh& mesh = *state.mesh;
    for (int i = 0; i < count; ++i) {
        const dtMeshTile* tile = nullptr;
        const dtPoly* poly = nullptr;
        if (dtStatusFailed(mesh.getTileAndPolyByRef(polys[i], &tile, &poly)) ||
            poly->getType() != DT_POLYTYPE_GROUND) {
            continue;
        }

        // getPolyHeight는 점을 수평으로 품는 지면 다각형에서만 성공한다(UE projectedPointOnPoly의
        // 안쪽 확인).
        float height = 0.0f;
        if (dtStatusFailed(state.context.query->getPolyHeight(polys[i], center, &height))) {
            continue;
        }

        float onPoly[3] = {center[0], height, center[2]};
        if (auto pushed = out.TryPushBack(
                NavLocation{navigation::FromRecastPoint(onPoly, state.origin), polys[i]});
            !pushed) {
            out.Clear();
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> NavMesh::SearchPathingDistance(const Vec3d& origin, double distance,
                                            NavPathingDistanceResult& out,
                                            const NavQueryFilter* queryFilter) noexcept {
    out.Reset();
    if (!navigation::IsFiniteVector(origin) || !math::IsFinite(distance) || !(distance > 0.0)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!IsValid()) {
        EmptyNavMesh("SearchPathingDistance");
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    State& state = *state_;
    const navigation::NavDetourFilter* filter =
        ResolveFilter(state, state.context, queryFilter, "SearchPathingDistance");
    if (filter == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    float queryExtent[3];
    QueryExtent(state, Optional<Vec3d>(), queryExtent);
    float center[3];
    navigation::ToRecastPoint(origin, state.origin, center);
    dtPolyRef start = 0;
    dtStatus status =
        state.context.query->findNearestPoly(center, queryExtent, filter, &start, nullptr);
    if (dtStatusFailed(status)) {
        DetourQueryFailed("SearchPathingDistance start search", status);
        return Result<void>::Success();
    }

    // 시작 다각형이 없으면 빈 결과다(UE는 지난 질의 node pool을 남긴다 — 3.7.4절 1).
    if (start == 0) {
        return out.Finish(false);
    }

    status = state.context.query->findPolysWithinPathDistance(start, center,
                                                              static_cast<float>(distance), filter);
    if (dtStatusFailed(status)) {
        DetourQueryFailed("SearchPathingDistance", status);
        return out.Finish(false);
    }

    const dtNodePool& pool = *state.context.query->getNodePool();
    const int nodeCount = pool.getNodeCount();
    for (int index = 1; index <= nodeCount; ++index) {
        const dtNode* node = pool.getNodeAtIdx(static_cast<unsigned int>(index));
        NavPathingDistanceNode value;
        value.poly = node->id;
        value.position = navigation::FromRecastPoint(node->pos, state.origin);
        value.expanded = (node->flags & (DT_NODE_OPEN | DT_NODE_CLOSED)) != 0;
        // 펼치지 않은 node는 거절된 가장 작은 거리를 cost 칸에 둔다(Rocks.patch — UE는 0).
        value.distance = static_cast<double>(value.expanded ? node->total : node->cost);
        if (auto added = out.Add(value); !added) {
            out.Reset();
            return added;
        }
    }

    if (auto finished = out.Finish(dtStatusDetail(status, DT_OUT_OF_NODES)); !finished) {
        return finished;
    }

    return Result<void>::Success();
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
        ResolveFilter(state, state.context, queryFilter, "RandomReachablePointInRadius");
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
    dtStatus status =
        state.context.query->findNearestPoly(center, extent, filter, &originRef, projected);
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
    status = state.context.query->findRandomPointAroundCircle(
        originRef, center, static_cast<float>(radius), filter, NavRandom01, &randomRef, point);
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

namespace {

// 상자와 겹치는 다각형을 모두 모은다(6.6절 — UE GetPolysInBox, 상한 없음). 할당 실패는 표지로
// 남기고 더 모으지 않는다.
class NavPolyRefCollector final : public dtPolyQuery {
public:
    explicit NavPolyRefCollector(Array<dtPolyRef>& refs) noexcept : refs_(refs) {
    }

    void process(const dtMeshTile*, dtPoly**, dtPolyRef* refs, int count) override {
        if (outOfMemory_ ||
            !refs_.TryAppend(Span<const dtPolyRef>(refs, static_cast<usize>(count)))) {
            outOfMemory_ = true;
        }
    }

    bool OutOfMemory() const noexcept {
        return outOfMemory_;
    }

private:
    Array<dtPolyRef>& refs_;
    bool outOfMemory_ = false;
};

} // namespace

Result<NavLocation>
NavMesh::RandomPointInNavigableRadius(const Vec3d& origin, double radius, RandomStream& random,
                                      const NavQueryFilter* queryFilter) noexcept {
    if (!navigation::IsFiniteVector(origin) || !math::IsFinite(radius) || radius < 0.0) {
        return Result<NavLocation>::Failure(ErrorCode::InvalidArgument);
    }

    if (!IsValid()) {
        EmptyNavMesh("RandomPointInNavigableRadius");
        return Result<NavLocation>::Failure(ErrorCode::NotReady);
    }

    State& state = *state_;
    const navigation::NavDetourFilter* filter =
        ResolveFilter(state, state.context, queryFilter, "RandomPointInNavigableRadius");
    if (filter == nullptr) {
        return Result<NavLocation>::Failure(ErrorCode::InvalidArgument);
    }

    // 원 안 임의 점(UE와 같은 난수 차례 — 각도, u1, u2)을 높이 무제한 범위로 투영한다.
    const double angle = math::TwoPi<double> * static_cast<double>(random.NextFloat01());
    const double sum =
        static_cast<double>(random.NextFloat01()) + static_cast<double>(random.NextFloat01());
    const double distance = radius * (sum > 1.0 ? 2.0 - sum : sum);
    const Vec3d candidate(origin.x + math::Cos(angle) * distance,
                          origin.y + math::Sin(angle) * distance, origin.z);
    float extent[3];
    navigation::ToRecastExtent(state.agent.defaultQueryExtent, extent);
    extent[1] = NavUnlimitedQueryHeight;
    float center[3];
    navigation::ToRecastPoint(candidate, state.origin, center);
    dtPolyRef ref = 0;
    float projected[3];
    dtStatus status = state.context.query->findNearestPoly(center, extent, filter, &ref, projected);
    if (dtStatusFailed(status)) {
        DetourQueryFailed("RandomPointInNavigableRadius projection", status);
        return Result<NavLocation>::Failure(ErrorCode::NotFound);
    }

    // 투영 점은 범위 상자(높이 무제한) 안이어야 한다(ProjectPoint와 같은 마지막 확인).
    const Vec3d onMesh = navigation::FromRecastPoint(projected, state.origin);
    if (ref != 0 && math::Abs(onMesh.x - candidate.x) <= state.agent.defaultQueryExtent.x &&
        math::Abs(onMesh.y - candidate.y) <= state.agent.defaultQueryExtent.y) {
        return Result<NavLocation>::Success(NavLocation{onMesh, ref});
    }

    // 대체 경로: 반경 상자(높이 무제한)의 다각형을 무작위로 보며 origin에 가장 가까운 점이 반경
    // 안인 첫 다각형을 고른다(못 고른 다각형은 마지막과 바꿔 지운다 — UE RemoveAtSwap).
    Array<dtPolyRef> refs(NavigationAllocator());
    NavPolyRefCollector collector(refs);
    navigation::ToRecastExtent(Vec3d(radius, radius, 0.0), extent);
    extent[1] = NavUnlimitedQueryHeight;
    navigation::ToRecastPoint(Vec3d(origin.x, origin.y, 0.0), state.origin, center);
    status = state.context.query->queryPolygons(center, extent, filter, &collector);
    if (collector.OutOfMemory()) {
        Log::Warning(navigation::LogNavigation,
                     "Navmesh RandomPointInNavigableRadius failed: out of memory collecting "
                     "polygons");
        return Result<NavLocation>::Failure(ErrorCode::OutOfMemory);
    }

    if (dtStatusFailed(status)) {
        DetourQueryFailed("RandomPointInNavigableRadius polygon search", status);
        return Result<NavLocation>::Failure(ErrorCode::NotFound);
    }

    // 고르기 난수는 32bit 범위다(넘으면 고르기가 치우치므로 크게 실패한다).
    if (refs.Size() > static_cast<usize>(NumericLimits<uint32>::Max())) {
        Log::Warning(navigation::LogNavigation,
                     "Navmesh RandomPointInNavigableRadius failed: {Count} candidate polygons "
                     "exceed the 32-bit selection range",
                     refs.Size());
        return Result<NavLocation>::Failure(ErrorCode::CapacityExceeded);
    }

    float originPoint[3];
    navigation::ToRecastPoint(origin, state.origin, originPoint);
    const double radiusSquared = radius * radius;
    while (!refs.IsEmpty()) {
        const usize index = random.NextUInt32Below(static_cast<uint32>(refs.Size()));
        float closest[3];
        if (dtStatusSucceed(state.context.query->closestPointOnPoly(refs[index], originPoint,
                                                                    closest, nullptr))) {
            const Vec3d point = navigation::FromRecastPoint(closest, state.origin);
            if ((point - origin).LengthSquared() < radiusSquared) {
                return Result<NavLocation>::Success(NavLocation{point, refs[index]});
            }
        }

        refs[index] = refs[refs.Size() - 1];
        (void)refs.TryRemoveAt(refs.Size() - 1, 1);
    }

    return Result<NavLocation>::Failure(ErrorCode::NotFound);
}

} // namespace rocks
