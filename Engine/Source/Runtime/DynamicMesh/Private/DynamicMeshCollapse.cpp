#include "DynamicMeshStorage.h"
#include "DynamicMeshWeld.h"

#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <DynamicMesh/DynamicMesh.h>

namespace rocks {

namespace {

// 접을 모서리가 사면체의 한 변인지다. 두 정점에 다른 부채꼴이 더 붙어 있어도 사면체는 포개진다.
bool IsTetrahedronEdge(const DynamicMesh& mesh, uint32 keep, uint32 remove,
                       const MeshIndexPair& opposing) noexcept {
    return mesh.FindTriangle(opposing[0], opposing[1], remove) != InvalidMeshId &&
           mesh.FindTriangle(opposing[0], opposing[1], keep) != InvalidMeshId;
}

} // namespace

MeshEditStatus DynamicMesh::CanCollapseEdge(uint32 keep, uint32 remove,
                                            const MeshCollapseOptions& options) const noexcept {
    if (!IsVertex(keep) || !IsVertex(remove)) {
        return MeshEditStatus::NotAVertex;
    }

    const uint32 edge = FindEdge(keep, remove);
    if (edge == InvalidMeshId) {
        return MeshEditStatus::NotAnEdge;
    }

    const MeshIndexPair sides = edges_[edge].triangles;
    const bool boundary = sides[1] == InvalidMeshId;
    MeshIndexPair opposing;
    opposing[0] = OpposingVertex(edge, sides[0]);
    if (!boundary) {
        opposing[1] = OpposingVertex(edge, sides[1]);
    }

    if (opposing[0] == opposing[1]) {
        return MeshEditStatus::CollapsesComponent;
    }

    // 두 정점이 함께 아는 다른 정점은 삼각형 구멍의 셋째 정점이다. 접으면 구멍이 메워진다.
    const detail::SharedNeighbors shared =
        detail::FindSharedNeighbors(*this, remove, keep, opposing);
    if (shared.blocked || (shared.any && !options.allowHoleCollapse)) {
        return MeshEditStatus::InvalidNeighborhood;
    }

    if (shared.turns) {
        return MeshEditStatus::OrientationMismatch;
    }

    if (!options.allowTetrahedronCollapse &&
        (shared.folds || (!boundary && IsTetrahedronEdge(*this, keep, remove, opposing)))) {
        return MeshEditStatus::CollapsesComponent;
    }

    if (!boundary && !options.allowBoundaryBridge) {
        // 모서리가 적은 쪽을 먼저 보면 아주 큰 부채꼴의 둘레를 거의 돌지 않는다.
        const bool keepIsSmaller = vertices_[keep].edgeCount < vertices_[remove].edgeCount;
        if (IsBoundaryVertex(keepIsSmaller ? keep : remove) &&
            IsBoundaryVertex(keepIsSmaller ? remove : keep)) {
            return MeshEditStatus::InvalidNeighborhood;
        }
    }

    // 없어질 삼각형의 나머지 모서리가 모두 경계면 떨어진 삼각형이나 사각형이다.
    for (uint32 side = 0; side < (boundary ? 1u : 2u); ++side) {
        for (const uint32 rim : triangles_[sides[side]].edges.ids) {
            if (rim != edge && !IsBoundaryEdge(rim)) {
                return attributes_.CanCollapse(edge) ? MeshEditStatus::Ok
                                                     : MeshEditStatus::AttributeSeam;
            }
        }
    }

    return MeshEditStatus::CollapsesComponent;
}

MeshEditStatus DynamicMesh::CollapseEdge(uint32 keep, uint32 remove, double t,
                                         const MeshCollapseOptions& options,
                                         MeshEdgeCollapse& collapse) noexcept {
    if (!math::IsFinite(t) || t < 0.0 || t > 1.0) {
        return MeshEditStatus::InvalidValue;
    }

    if (const MeshEditStatus checked = CanCollapseEdge(keep, remove, options);
        checked != MeshEditStatus::Ok) {
        return checked;
    }

    MeshEdgeCollapse result;
    result.keptVertex = keep;
    result.removedVertex = remove;
    result.t = t;
    result.removedEdge = FindEdge(keep, remove);
    result.removedTriangles = edges_[result.removedEdge].triangles;
    const uint32 sideCount = result.removedTriangles[1] == InvalidMeshId ? 1 : 2;
    for (uint32 side = 0; side < sideCount; ++side) {
        result.opposingVertices[side] =
            OpposingVertex(result.removedEdge, result.removedTriangles[side]);
    }

    attributes_.OnCollapseEdge(result);
    // 두 삼각형을 떼면 접을 모서리와, 다른 삼각형이 없던 모서리가 함께 없어진다. 남은 모서리는
    // remove와 keep에 하나씩이거나 한쪽에만 있다. 앞의 것은 옮기면서 붙인다.
    const Vec3d position = Lerp(vertices_[keep].position, vertices_[remove].position, t);
    for (uint32 side = 0; side < sideCount; ++side) {
        DetachTriangle(result.removedTriangles[side]);
        detail::RemoveExisting(triangles_, result.removedTriangles[side]);
    }

    MoveVertexInto(remove, keep);
    vertices_[keep].position = position;
    for (uint32 side = 0; side < sideCount; ++side) {
        const uint32 opposing = result.opposingVertices[side];
        result.keptEdges[side] = FindEdge(keep, opposing);
        RemoveIfIsolated(opposing);
    }

    MarkTopologyChanged();
    collapse = result;
    return MeshEditStatus::Ok;
}

void DynamicMesh::WeldEdges(uint32 keep, uint32 remove) noexcept {
    ROCKS_ASSERT(IsBoundaryEdge(keep) && IsBoundaryEdge(remove));
    const uint32 triangle = edges_[remove].triangles[0];
    MeshIndexTriple& edges = triangles_[triangle].edges;
    edges[edges.IndexOf(remove)] = keep;
    edges_[keep].triangles[1] = triangle;
    DestroyEdge(remove);
}

void DynamicMesh::MoveVertexInto(uint32 from, uint32 to) noexcept {
    while (vertices_[from].firstEdge != InvalidMeshId) {
        const uint32 edge = vertices_[from].firstEdge;
        for (const uint32 triangle : edges_[edge].triangles.ids) {
            if (triangle == InvalidMeshId) {
                continue;
            }

            // 삼각형은 from에 닿는 두 모서리에서 만나므로 둘째에는 이미 고쳐져 있다.
            MeshIndexTriple& corners = triangles_[triangle].vertices;
            if (const uint32 slot = corners.IndexOf(from); slot != 3) {
                corners[slot] = to;
                ++vertices_[to].triangleCount;
            }
        }

        const uint32 existing = FindEdge(OtherVertex(edge, from), to);
        if (existing == InvalidMeshId) {
            ReplaceEdgeVertex(edge, from, to);
        } else {
            WeldEdges(existing, edge);
        }
    }

    detail::RemoveExisting(vertices_, from);
}

} // namespace rocks
