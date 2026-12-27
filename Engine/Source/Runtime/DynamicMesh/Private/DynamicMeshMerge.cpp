#include "DynamicMeshStorage.h"
#include "DynamicMeshWeld.h"

#include <Core/Math/MathUtility.h>
#include <DynamicMesh/DynamicMesh.h>

namespace rocks {

namespace {

// 경계 모서리의 두 정점을 그 삼각형이 도는 차례로 준다.
MeshIndexPair OrientedEnds(const DynamicMesh& mesh, uint32 edge) noexcept {
    const uint32 triangle = mesh.EdgeTriangles(edge)[0];
    const uint32 slot = mesh.TriangleEdges(triangle).IndexOf(edge);
    const MeshIndexTriple corners = mesh.TriangleVertices(triangle);
    return {{corners[slot], corners[(slot + 1) % 3]}};
}

} // namespace

MeshEditStatus DynamicMesh::MergeEdges(uint32 keep, uint32 discard, double t,
                                       const MeshEdgeMergeOptions& options,
                                       MeshEdgeMerge& merge) noexcept {
    if (!IsEdge(keep) || !IsEdge(discard)) {
        return MeshEditStatus::NotAnEdge;
    }

    if (!math::IsFinite(t) || t < 0.0 || t > 1.0) {
        return MeshEditStatus::InvalidValue;
    }

    if (!IsBoundaryEdge(keep) || !IsBoundaryEdge(discard)) {
        return MeshEditStatus::NotABoundaryEdge;
    }

    if (keep == discard) {
        return MeshEditStatus::InvalidNeighborhood;
    }

    // 붙인 모서리는 두 삼각형이 서로 반대로 지난다. 그래서 짝은 엇갈린다.
    const MeshIndexPair kept = OrientedEnds(*this, keep);
    const MeshIndexPair ends = OrientedEnds(*this, discard);
    const MeshIndexPair removed{{ends[1], ends[0]}};
    // 나눠 쓰는 정점에서 둘 다 나가거나 둘 다 들어오면 짝이 어긋난다.
    if (kept[0] == ends[0] || kept[1] == ends[1]) {
        return MeshEditStatus::OrientationMismatch;
    }

    const uint32 movedTriangle = edges_[discard].triangles[0];
    if (OpposingVertex(keep, edges_[keep].triangles[0]) == OpposingVertex(discard, movedTriangle)) {
        return MeshEditStatus::InvalidNeighborhood;
    }

    if (options.checkPositions) {
        const Vec3d& a = vertices_[kept[0]].position;
        const Vec3d& b = vertices_[kept[1]].position;
        const Vec3d& c = vertices_[removed[0]].position;
        const Vec3d& d = vertices_[removed[1]].position;
        if (DistanceSquared(a, c) + DistanceSquared(b, d) >
            DistanceSquared(a, d) + DistanceSquared(b, c)) {
            return MeshEditStatus::OrientationMismatch;
        }
    }

    const bool moves[2] = {kept[0] != removed[0], kept[1] != removed[1]};
    bool turns = false;
    for (uint32 end = 0; end < 2; ++end) {
        if (!moves[end]) {
            continue;
        }

        const detail::SharedNeighbors shared =
            detail::FindSharedNeighbors(*this, removed[end], kept[end], {});
        if (shared.blocked || shared.folds || FindEdge(kept[end], removed[end]) != InvalidMeshId) {
            return MeshEditStatus::InvalidNeighborhood;
        }

        turns = turns || shared.turns;
    }

    // 짝이 아닌 두 끝이 이어져 있으면 붙인 뒤 모서리 하나에 셋이 모인다.
    if (moves[0] && moves[1] &&
        (FindEdge(kept[0], removed[1]) != InvalidMeshId ||
         FindEdge(kept[1], removed[0]) != InvalidMeshId)) {
        return MeshEditStatus::InvalidNeighborhood;
    }

    if (turns) {
        return MeshEditStatus::OrientationMismatch;
    }

    MeshEdgeMerge result;
    result.keptEdge = keep;
    result.removedEdge = discard;
    result.keptVertices = kept;
    result.t = t;
    for (uint32 end = 0; end < 2; ++end) {
        if (moves[end]) {
            attributes_.OnMergeVertex(kept[end], removed[end], t);
        }
    }

    // 삼각형의 정점은 아래에서 두 끝을 옮길 때 고친다.
    WeldEdges(keep, discard);
    for (uint32 end = 0; end < 2; ++end) {
        if (moves[end]) {
            result.removedVertices[end] = removed[end];
            const Vec3d position =
                Lerp(vertices_[kept[end]].position, vertices_[removed[end]].position, t);
            MoveVertexInto(removed[end], kept[end]);
            vertices_[kept[end]].position = position;
        }
    }

    MarkTopologyChanged();
    merge = result;
    return MeshEditStatus::Ok;
}

MeshEditStatus DynamicMesh::MergeVertices(uint32 keep, uint32 remove, double t,
                                          const MeshVertexMergeOptions& options,
                                          MeshVertexMerge& merge) noexcept {
    if (!IsVertex(keep) || !IsVertex(remove)) {
        return MeshEditStatus::NotAVertex;
    }

    if (keep == remove || !math::IsFinite(t) || t < 0.0 || t > 1.0) {
        return MeshEditStatus::InvalidValue;
    }

    MeshVertexMerge result;
    result.keptVertex = keep;
    result.removedVertex = remove;
    result.t = t;
    if (FindEdge(keep, remove) != InvalidMeshId) {
        MeshCollapseOptions collapseOptions;
        collapseOptions.allowHoleCollapse = true;
        collapseOptions.allowBoundaryBridge = true;
        collapseOptions.allowTetrahedronCollapse = true;
        const MeshEditStatus status =
            CollapseEdge(keep, remove, t, collapseOptions, result.collapse);
        if (status == MeshEditStatus::Ok) {
            result.kind = MeshVertexMergeKind::EdgeCollapsed;
            merge = result;
        }

        return status;
    }

    // 함께 아는 정점이 여럿이면 모두 한꺼번에 붙는다. 하나라도 붙일 수 없으면 거부한다.
    const detail::SharedNeighbors shared = detail::FindSharedNeighbors(*this, remove, keep, {});
    if (shared.blocked || shared.folds) {
        return MeshEditStatus::InvalidNeighborhood;
    }

    if (shared.turns) {
        return MeshEditStatus::OrientationMismatch;
    }

    const bool joinsFans =
        vertices_[keep].triangleCount != 0 && vertices_[remove].triangleCount != 0;
    if (!shared.any && joinsFans && !options.allowInteriorBowties &&
        (!IsBoundaryVertex(keep) || !IsBoundaryVertex(remove))) {
        return MeshEditStatus::CreatesBowtie;
    }

    const Vec3d position = Lerp(vertices_[keep].position, vertices_[remove].position, t);
    // 함께 아는 정점으로 가는 두 모서리는 옮기면서 붙는다.
    attributes_.OnMergeVertex(keep, remove, t);
    MoveVertexInto(remove, keep);
    vertices_[keep].position = position;
    result.kind =
        shared.any ? MeshVertexMergeKind::EdgesMerged : MeshVertexMergeKind::VerticesJoined;
    MarkTopologyChanged();
    merge = result;
    return MeshEditStatus::Ok;
}

MeshEditStatus DynamicMesh::SplitVertex(uint32 vertex, Span<const uint32> triangles,
                                        MeshVertexSplit& split) noexcept {
    if (!IsVertex(vertex)) {
        return MeshEditStatus::NotAVertex;
    }

    if (triangles.IsEmpty()) {
        return MeshEditStatus::InvalidValue;
    }

    for (const uint32 triangle : triangles) {
        if (!IsTriangle(triangle)) {
            return MeshEditStatus::NotATriangle;
        }

        if (!triangles_[triangle].vertices.Contains(vertex)) {
            return MeshEditStatus::InvalidValue;
        }
    }

    // 두 번 준 삼각형은 셀 필요가 없다.
    const uint32 cornerCount = triangles.Size() < vertices_[vertex].triangleCount
                                   ? static_cast<uint32>(triangles.Size())
                                   : vertices_[vertex].triangleCount;
    // 새로 만드는 원소는 옮긴 쪽과 남은 쪽이 함께 쓰던 것이라 적은 쪽의 삼각형보다 많지 않다.
    const uint32 half = vertices_[vertex].triangleCount / 2;
    if (const MeshEditStatus reserved =
            attributes_.ReserveElements(cornerCount < half ? cornerCount : half);
        reserved != MeshEditStatus::Ok) {
        return reserved;
    }

    // 갈라지는 모서리는 이 정점의 모서리이면서 옮길 삼각형의 모서리다.
    const uint32 edgeCount = vertices_[vertex].edgeCount;
    const uint32 splitLimit = cornerCount < edgeCount / 2 ? cornerCount * 2 : edgeCount;
    if (const MeshEditStatus reserved = ReserveMore(1, splitLimit, 0);
        reserved != MeshEditStatus::Ok) {
        return reserved;
    }

    Vertex copy;
    copy.position = vertices_[vertex].position;
    const uint32 added = detail::AddReserved(vertices_, copy);
    for (const uint32 triangle : triangles) {
        MeshIndexTriple& corners = triangles_[triangle].vertices;
        if (const uint32 slot = corners.IndexOf(vertex); slot != 3) {
            corners[slot] = added;
            --vertices_[vertex].triangleCount;
            ++vertices_[added].triangleCount;
        }
    }

    uint32 edge = vertices_[vertex].firstEdge;
    for (uint32 step = 0; step < edgeCount; ++step) {
        const uint32 next = NextEdge(edge, vertex);
        const MeshIndexPair sides = edges_[edge].triangles;
        const bool firstMoved = triangles_[sides[0]].vertices.Contains(added);
        const bool secondMoved =
            sides[1] != InvalidMeshId && triangles_[sides[1]].vertices.Contains(added);
        if (firstMoved && (secondMoved || sides[1] == InvalidMeshId)) {
            ReplaceEdgeVertex(edge, vertex, added);
        } else if (firstMoved || secondMoved) {
            const uint32 moved = firstMoved ? sides[0] : sides[1];
            const uint32 created = CreateEdge(added, OtherVertex(edge, vertex));
            MeshIndexTriple& movedEdges = triangles_[moved].edges;
            movedEdges[movedEdges.IndexOf(edge)] = created;
            AddEdgeTriangle(created, moved);
            edges_[edge].triangles = {{firstMoved ? sides[1] : sides[0], InvalidMeshId}};
        }

        edge = next;
    }

    attributes_.OnSplitVertex(vertex, added);
    MarkTopologyChanged();
    split.vertex = vertex;
    split.newVertex = added;
    return MeshEditStatus::Ok;
}

} // namespace rocks
