// 경로 탐색의 단계 보기(Docs/Design/Navigation 10.3.1절 — UE
// FPImplRecastNavMesh::DebugPathfinding).
#include <Navigation/NavMesh.h>
#include <Navigation/NavSearchStep.h>

#include "NavCoordinates.h"
#include "NavMeshState.h"
#include "NavQueryInput.h"
#include "NavValidation.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>

#include <DetourCommon.h>
#include <DetourNode.h>

namespace rocks {

namespace {

constexpr int SearchVertexFloats = 3;

// 단계를 다시 돌릴 수 있게 투영한 입력이다. 좌표는 Recast다.
struct SearchInput {
    dtPolyRef startRef = 0;
    // 끝점이 navmesh 밖이면 0이다.
    dtPolyRef endRef = 0;
    float start[SearchVertexFloats] = {};
    float end[SearchVertexFloats] = {};
    float heuristicScale = 0.0f;
    float costLimit = 0.0f;
    const navigation::NavDetourFilter* filter = nullptr;
};

dtStatus BeginSearch(dtNavMeshQuery& query, const SearchInput& input) noexcept {
    return query.initSlicedFindPath(input.startRef, input.endRef, input.start, input.end,
                                    input.heuristicScale, input.costLimit, input.filter);
}

bool SameSearchNode(const dtNode& a, const dtNode& b) noexcept {
    return a.flags == b.flags && a.pidx == b.pidx && a.cost == b.cost && a.total == b.total &&
           a.pos[0] == b.pos[0] && a.pos[1] == b.pos[1] && a.pos[2] == b.pos[2];
}

bool CopySearchNodes(const dtNodePool& pool, Array<dtNode>& out) noexcept {
    out.Clear();
    const int count = pool.getNodeCount();
    if (!out.TryReserve(static_cast<usize>(count))) {
        return false;
    }

    for (int index = 1; index <= count; ++index) {
        (void)out.TryPushBack(*pool.getNodeAtIdx(static_cast<unsigned int>(index)));
    }

    return true;
}

// 지금까지 끝에 가장 가까이 간 node다. 끝 다각형에 닿았으면 그 node 가운데 가장 싼 것이다: tile
// 경계의 다각형은 들어온 쪽마다 node가 있고, 탐색은 그 가운데 가장 싼 것에서 끝난다.
unsigned int BestSearchNode(const dtNavMeshQuery& query, dtPolyRef endRef) noexcept {
    const dtNodePool& pool = *query.getNodePool();
    unsigned int best = pool.getNodeIdx(query.getSlicedBestNode());
    const dtNode* const nearest = pool.getNodeAtIdx(best);
    if (nearest == nullptr || endRef == 0 || nearest->id != endRef) {
        return best;
    }

    const unsigned int count = static_cast<unsigned int>(pool.getNodeCount());
    for (unsigned int index = 1; index <= count; ++index) {
        const dtNode& node = *pool.getNodeAtIdx(index);
        if (node.id == endRef && node.flags != 0 && node.total < pool.getNodeAtIdx(best)->total) {
            best = index;
        }
    }

    return best;
}

// 지금 node pool을 out에 옮긴다. best는 가장 나은 node의 pool 번호다. previous는 앞 단계의
// node다. pool의 번호는 탐색 동안 그대로다.
Result<void> CollectSearchNodes(const NavMesh::State& state, const dtNavMeshQuery& query,
                                unsigned int best, Span<const dtNode> previous,
                                NavSearchStep& out) noexcept {
    const dtNodePool& pool = *query.getNodePool();
    const int count = pool.getNodeCount();
    // pool 번호(1부터)마다 out.nodes의 번호다.
    Array<int32> slots(NavigationAllocator());
    if (!out.nodes.TryReserve(static_cast<usize>(count)) ||
        !slots.TryResize(static_cast<usize>(count) + 1)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    slots[0] = -1;

    for (int index = 0; index < count; ++index) {
        const dtNode& source = *pool.getNodeAtIdx(static_cast<unsigned int>(index + 1));
        const usize slot = static_cast<usize>(index);
        slots[slot + 1] = -1;
        // 비용 상한을 넘어 열지 않은 node다. 닿지 않은 다각형이라 뺀다. 부모가 되지도 않는다.
        if (source.flags == 0) {
            continue;
        }

        const dtMeshTile* tile = nullptr;
        const dtPoly* poly = nullptr;
        if (const dtStatus status = state.mesh->getTileAndPolyByRef(source.id, &tile, &poly);
            dtStatusFailed(status)) {
            navigation::DetourQueryFailed("InspectSearch node", status);
            return Result<void>::Failure(ErrorCode::DependencyFailed);
        }

        NavSearchNode node;
        node.poly = static_cast<NavPolyRef>(source.id);
        node.position = navigation::FromRecastPoint(source.pos, state.origin);
        node.cost = static_cast<double>(source.cost);
        node.totalCost = static_cast<double>(source.total);
        node.firstVertex = static_cast<uint32>(out.vertices.Size());
        node.vertexCount = poly->vertCount;
        node.open = (source.flags & DT_NODE_OPEN) != 0;
        node.link = poly->getType() != DT_POLYTYPE_GROUND;
        node.changed = slot >= previous.Size() || !SameSearchNode(source, previous[slot]);
        for (unsigned char corner = 0; corner < poly->vertCount; ++corner) {
            const float* const vertex =
                &tile->verts[static_cast<usize>(poly->verts[corner]) * SearchVertexFloats];
            if (!out.vertices.TryPushBack(navigation::FromRecastPoint(vertex, state.origin))) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        slots[slot + 1] = static_cast<int32>(out.nodes.Size());
        (void)out.nodes.TryPushBack(node);
    }

    // 부모가 자식보다 뒤 번호일 수 있어 번호를 모두 정한 뒤에 잇는다.
    for (int index = 1; index <= count; ++index) {
        const int32 slot = slots[static_cast<usize>(index)];
        if (slot >= 0) {
            const dtNode& source = *pool.getNodeAtIdx(static_cast<unsigned int>(index));
            out.nodes[static_cast<usize>(slot)].parent = slots[source.pidx];
        }
    }

    out.best = slots[best];
    for (int32 index = out.best; index >= 0; index = out.nodes[static_cast<usize>(index)].parent) {
        out.nodes[static_cast<usize>(index)].bestPath = true;
    }

    return Result<void>::Success();
}

} // namespace

Result<void> NavMesh::InspectSearch(const NavPathQuery& query, int32 step,
                                    NavSearchStep& out) noexcept {
    out.Clear();
    if (!navigation::IsValidPathQuery(query)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!IsValid()) {
        navigation::EmptyNavMesh("InspectSearch");
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    State& state = *state_;
    dtNavMeshQuery& detour = *state.context.query;
    SearchInput input;
    input.filter = navigation::ResolveFilter(state, state.context, query.filter, "InspectSearch");
    if (input.filter == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    input.heuristicScale = input.filter->HeuristicScale(state.generation.heuristicScale);
    input.costLimit = navigation::DetourCostLimit(query.costLimit);
    float extent[SearchVertexFloats];
    navigation::QueryExtent(state, query.queryExtent, extent);
    float start[SearchVertexFloats];
    float end[SearchVertexFloats];
    navigation::ToRecastPoint(query.start, state.origin, start);
    navigation::ToRecastPoint(query.end, state.origin, end);
    dtStatus status =
        detour.findNearestPoly(start, extent, input.filter, &input.startRef, input.start);
    if (dtStatusSucceed(status)) {
        status = detour.findNearestPoly(end, extent, input.filter, &input.endRef, input.end);
    }

    if (dtStatusFailed(status)) {
        navigation::DetourQueryFailed("InspectSearch projection", status);
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    if (input.startRef == 0 || (input.endRef == 0 && query.requireNavigableEndLocation)) {
        return Result<void>::Success();
    }

    if (input.endRef == 0) {
        dtVcopy(input.end, end);
    }

    status = BeginSearch(detour, input);
    uint32 stepCount = 0;
    while (dtStatusInProgress(status)) {
        ++stepCount;
        status = detour.updateSlicedFindPath(1, nullptr);
    }

    if (dtStatusFailed(status)) {
        navigation::DetourQueryFailed("InspectSearch search", status);
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    // 탐색이 끝난 node다. 비용이 같은 node가 여럿이면 heap 차례가 정하므로 결과에서 읽는다.
    const unsigned int finalBest = detour.getNodePool()->getNodeIdx(detour.getSlicedBestNode());
    out.stepCount = stepCount;
    if (step < 0 || stepCount == 0) {
        return Result<void>::Success();
    }

    // 같은 navmesh와 입력이면 탐색은 늘 같은 차례로 간다. 처음부터 그 단계까지 다시 간다.
    out.step = math::Min(static_cast<uint32>(step), stepCount - 1);
    Array<dtNode> previous(NavigationAllocator());
    (void)BeginSearch(detour, input);
    for (uint32 done = 0; done < out.step; ++done) {
        if (done + 1 == out.step && !CopySearchNodes(*detour.getNodePool(), previous)) {
            out.Clear();
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        (void)detour.updateSlicedFindPath(1, nullptr);
    }

    // 마지막 단계에서는 FindPath가 끝난 node를 쓴다. 마지막 갱신이 만든 node면 아직 없다.
    const dtNodePool& pool = *detour.getNodePool();
    unsigned int best = BestSearchNode(detour, input.endRef);
    if (out.step + 1 == stepCount && finalBest != 0 &&
        finalBest <= static_cast<unsigned int>(pool.getNodeCount()) &&
        pool.getNodeAtIdx(finalBest)->flags != 0) {
        best = finalBest;
    }

    Result<void> collected = CollectSearchNodes(state, detour, best, previous.View(), out);
    if (!collected) {
        out.Clear();
    }

    return collected;
}

Result<NavWall> NavMesh::FindNearestWall(const Vec3d& origin, const Optional<double>& maxRadius,
                                         const NavQueryFilter* queryFilter) noexcept {
    if (!navigation::IsFiniteVector(origin) ||
        (maxRadius.HasValue() && !(maxRadius.Value() >= 0.0))) {
        return Result<NavWall>::Failure(ErrorCode::InvalidArgument);
    }

    if (!IsValid()) {
        navigation::EmptyNavMesh("FindNearestWall");
        return Result<NavWall>::Failure(ErrorCode::NotReady);
    }

    State& state = *state_;
    const navigation::NavDetourFilter* filter =
        navigation::ResolveFilter(state, state.context, queryFilter, "FindNearestWall");
    if (filter == nullptr) {
        return Result<NavWall>::Failure(ErrorCode::InvalidArgument);
    }

    float extent[SearchVertexFloats];
    navigation::QueryExtent(state, Optional<Vec3d>(), extent);
    float center[SearchVertexFloats];
    navigation::ToRecastPoint(origin, state.origin, center);
    dtPolyRef ref = 0;
    float nearest[SearchVertexFloats];
    dtStatus status = state.context.query->findNearestPoly(center, extent, filter, &ref, nearest);
    if (dtStatusFailed(status) || ref == 0) {
        return Result<NavWall>::Failure(ErrorCode::NotFound);
    }

    // Detour는 벽을 찾지 못하면 hit을 쓰지 않는다. 벽이 있을 수 없는 자리로 두어 그것을 가린다.
    constexpr float NoWall = NumericLimits<float>::Max();
    float distance = 0.0f;
    float hit[SearchVertexFloats] = {NoWall, NoWall, NoWall};
    float normal[SearchVertexFloats];
    const float radius =
        maxRadius.HasValue() ? navigation::DetourCostLimit(maxRadius.Value()) : NoWall;
    status = state.context.query->findDistanceToWall(ref, nearest, radius, filter, &distance, hit,
                                                     normal);
    if (dtStatusFailed(status)) {
        navigation::DetourQueryFailed("FindNearestWall", status);
        return Result<NavWall>::Failure(ErrorCode::NotFound);
    }

    if (hit[0] == NoWall) {
        return Result<NavWall>::Failure(ErrorCode::NotFound);
    }

    return Result<NavWall>::Success(
        NavWall{navigation::FromRecastPoint(hit, state.origin), static_cast<double>(distance)});
}

} // namespace rocks
