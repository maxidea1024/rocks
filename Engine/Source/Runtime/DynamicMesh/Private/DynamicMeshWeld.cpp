#include "DynamicMeshWeld.h"

namespace rocks::detail {

namespace {

// 경계 모서리의 삼각형이 vertex에서 나가는 쪽으로 도는지다.
bool LeavesVertex(const DynamicMesh& mesh, uint32 edge, uint32 vertex) noexcept {
    const MeshIndexTriple corners = mesh.TriangleVertices(mesh.EdgeTriangles(edge)[0]);
    return corners[(corners.IndexOf(vertex) + 1) % 3] == mesh.OtherVertex(edge, vertex);
}

} // namespace

SharedNeighbors FindSharedNeighbors(const DynamicMesh& mesh, uint32 from, uint32 to,
                                    const MeshIndexPair& except) noexcept {
    SharedNeighbors shared;
    for (const uint32 edge : mesh.VertexEdges(from)) {
        const uint32 neighbor = mesh.OtherVertex(edge, from);
        if (neighbor == to || except.Contains(neighbor)) {
            continue;
        }

        const uint32 other = mesh.FindEdge(neighbor, to);
        if (other == InvalidMeshId) {
            continue;
        }

        shared.any = true;
        if (!mesh.IsBoundaryEdge(edge) || !mesh.IsBoundaryEdge(other)) {
            shared.blocked = true;
            continue;
        }

        shared.folds = shared.folds || mesh.OpposingVertex(edge, mesh.EdgeTriangles(edge)[0]) ==
                                           mesh.OpposingVertex(other, mesh.EdgeTriangles(other)[0]);
        shared.turns =
            shared.turns || LeavesVertex(mesh, edge, from) == LeavesVertex(mesh, other, to);
    }

    return shared;
}

} // namespace rocks::detail
