#include "DynamicMeshModel.h"

#include <TestSupport/Test.h>

namespace rocks::dynamic_mesh_test {

bool DynamicMeshModel::Read(const DynamicMesh& mesh) noexcept {
    vertices_.Clear();
    triangles_.Clear();
    if (!vertices_.TryResize(mesh.VertexIdLimit()) ||
        !triangles_.TryResize(mesh.TriangleIdLimit())) {
        return false;
    }

    for (const uint32 vertex : mesh.Vertices()) {
        vertices_[vertex] = true;
    }

    for (const uint32 triangle : mesh.Triangles()) {
        triangles_[triangle] = mesh.TriangleVertices(triangle);
    }

    return true;
}

void DynamicMeshModel::SetVertex(uint32 vertex, bool alive) noexcept {
    if (vertex >= vertices_.Size()) {
        CHECK(vertices_.TryResize(usize{vertex} + 1));
    }

    vertices_[vertex] = alive;
}

void DynamicMeshModel::SetTriangle(uint32 triangle, const MeshIndexTriple& vertices) noexcept {
    if (triangle >= triangles_.Size()) {
        CHECK(triangles_.TryResize(usize{triangle} + 1));
    }

    triangles_[triangle] = vertices;
}

void DynamicMeshModel::DropIsolated(const MeshIndexTriple& vertices) noexcept {
    for (const uint32 vertex : vertices.ids) {
        if (CountVertexUses(vertex) == 0) {
            vertices_[vertex] = false;
        }
    }
}

uint32 DynamicMeshModel::CountEdgeUses(uint32 a, uint32 b, uint32 except) const noexcept {
    uint32 uses = 0;
    for (uint32 triangle = 0; triangle < TriangleLimit(); ++triangle) {
        uses += triangle != except && IsTriangle(triangle) && triangles_[triangle].Contains(a) &&
                        triangles_[triangle].Contains(b)
                    ? 1
                    : 0;
    }

    return uses;
}

uint32 DynamicMeshModel::CountVertexUses(uint32 vertex) const noexcept {
    uint32 uses = 0;
    for (uint32 triangle = 0; triangle < TriangleLimit(); ++triangle) {
        uses += IsTriangle(triangle) && triangles_[triangle].Contains(vertex) ? 1 : 0;
    }

    return uses;
}

bool DynamicMeshModel::Matches(const DynamicMesh& mesh) const noexcept {
    uint32 vertices = 0;
    for (uint32 vertex = 0; vertex < vertices_.Size(); ++vertex) {
        if (mesh.IsVertex(vertex) != vertices_[vertex]) {
            return false;
        }

        vertices += vertices_[vertex] ? 1 : 0;
    }

    uint32 triangles = 0;
    uint32 boundarySides = 0;
    uint32 innerSides = 0;
    for (uint32 triangle = 0; triangle < TriangleLimit(); ++triangle) {
        if (mesh.IsTriangle(triangle) != IsTriangle(triangle)) {
            return false;
        }

        if (!IsTriangle(triangle)) {
            continue;
        }

        const MeshIndexTriple& corners = triangles_[triangle];
        if (mesh.TriangleVertices(triangle) != corners) {
            return false;
        }

        ++triangles;
        for (uint32 side = 0; side < 3; ++side) {
            const bool shared =
                CountEdgeUses(corners[side], corners[(side + 1) % 3], triangle) != 0;
            const uint32 edge = mesh.TriangleEdges(triangle)[side];
            if (mesh.IsBoundaryEdge(edge) == shared) {
                return false;
            }

            (shared ? innerSides : boundarySides) += 1;
        }
    }

    return vertices == mesh.VertexCount() && triangles == mesh.TriangleCount() &&
           mesh.EdgeCount() == boundarySides + innerSides / 2;
}

} // namespace rocks::dynamic_mesh_test
