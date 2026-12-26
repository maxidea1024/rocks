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

uint32 DynamicMeshModel::CountFans(uint32 vertex) const noexcept {
    Array<uint32> open(triangles_.GetAllocator());
    for (uint32 triangle = 0; triangle < TriangleLimit(); ++triangle) {
        if (IsTriangle(triangle) && triangles_[triangle].Contains(vertex)) {
            CHECK(open.TryPushBack(triangle));
        }
    }

    uint32 fans = 0;
    Array<uint32> frontier(triangles_.GetAllocator());
    while (!open.IsEmpty()) {
        ++fans;
        CHECK(frontier.TryPushBack(open.Last()));
        CHECK(open.TryPopBack());
        while (!frontier.IsEmpty()) {
            const MeshIndexTriple current = triangles_[frontier.Last()];
            CHECK(frontier.TryPopBack());
            for (usize index = open.Size(); index-- > 0;) {
                uint32 common = 0;
                for (const uint32 corner : triangles_[open[index]].ids) {
                    common += current.Contains(corner) ? 1 : 0;
                }

                if (common >= 2) {
                    CHECK(frontier.TryPushBack(open[index]));
                    CHECK(open.TryRemoveAt(index));
                }
            }
        }
    }

    return fans;
}

bool DynamicMeshModel::MatchesVertex(const DynamicMesh& mesh, uint32 vertex) const noexcept {
    uint32 neighbors = 0;
    bool boundary = false;
    for (uint32 other = 0; other < VertexLimit(); ++other) {
        const uint32 uses = other == vertex ? 0 : CountEdgeUses(vertex, other, InvalidMeshId);
        neighbors += uses != 0 ? 1 : 0;
        boundary = boundary || uses == 1;
        if (mesh.IsVertex(other) &&
            (mesh.FindEdge(vertex, other) != InvalidMeshId) != (uses != 0)) {
            return false;
        }
    }

    // 고리에 같은 이웃이 두 번 나오면 다른 하나가 빠진 것이므로 수와 이웃 관계만 보면 된다.
    uint32 ringNeighbors = 0;
    uint32 last = InvalidMeshId;
    for (const uint32 other : mesh.VertexNeighbors(vertex)) {
        ++ringNeighbors;
        if (other == last || CountEdgeUses(vertex, other, InvalidMeshId) == 0) {
            return false;
        }

        last = other;
    }

    uint32 ringTriangles = 0;
    Array<bool> seen(triangles_.GetAllocator());
    CHECK(seen.TryResize(TriangleLimit()));
    for (const uint32 triangle : mesh.VertexTriangles(vertex)) {
        ++ringTriangles;
        if (!IsTriangle(triangle) || !triangles_[triangle].Contains(vertex) || seen[triangle]) {
            return false;
        }

        seen[triangle] = true;
    }

    Array<uint32> fanTriangles(triangles_.GetAllocator());
    Array<MeshFan> fans(triangles_.GetAllocator());
    CHECK(mesh.VertexFans(vertex, fanTriangles, fans));
    const uint32 expectedFans = CountFans(vertex);
    return ringNeighbors == neighbors && ringTriangles == CountVertexUses(vertex) &&
           mesh.IsBoundaryVertex(vertex) == boundary &&
           mesh.IsBowtieVertex(vertex) == (expectedFans > 1) && fans.Size() == expectedFans &&
           fanTriangles.Size() == ringTriangles;
}

bool DynamicMeshModel::MatchesAround(const DynamicMesh& mesh) const noexcept {
    for (uint32 vertex = 0; vertex < VertexLimit(); ++vertex) {
        if (vertices_[vertex] && !MatchesVertex(mesh, vertex)) {
            return false;
        }
    }

    for (uint32 triangle = 0; triangle < TriangleLimit(); ++triangle) {
        if (!IsTriangle(triangle)) {
            continue;
        }

        const MeshIndexTriple& corners = triangles_[triangle];
        const uint32 found = mesh.FindTriangle(corners[2], corners[0], corners[1]);
        if (!mesh.IsTriangle(found) || !triangles_[found].Contains(corners[0]) ||
            !triangles_[found].Contains(corners[1]) || !triangles_[found].Contains(corners[2])) {
            return false;
        }
    }

    return true;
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
