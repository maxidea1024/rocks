#include "DynamicMeshTestSupport.h"

#include <Core/Math/MathUtility.h>
#include <DynamicMesh/DynamicMeshCheck.h>
#include <TestSupport/Test.h>

namespace rocks::dynamic_mesh_test {

bool IsSound(const DynamicMesh& mesh) noexcept {
    MeshCheckIssue issue;
    auto checked = CheckMesh(mesh, MeshCheckOptions{}, issue);
    CHECK(checked);
    CHECK(issue.rule == MeshCheckRule::None);
    return checked && checked.Value();
}

bool IsSameMesh(const DynamicMesh& left, const DynamicMesh& right) noexcept {
    if (left.VertexCount() != right.VertexCount() || left.EdgeCount() != right.EdgeCount() ||
        left.TriangleCount() != right.TriangleCount()) {
        return false;
    }

    for (const uint32 vertex : left.Vertices()) {
        if (!right.IsVertex(vertex) || left.Position(vertex) != right.Position(vertex) ||
            left.VertexEdgeCount(vertex) != right.VertexEdgeCount(vertex) ||
            left.VertexTriangleCount(vertex) != right.VertexTriangleCount(vertex)) {
            return false;
        }
    }

    for (const uint32 edge : left.Edges()) {
        if (!right.IsEdge(edge) || left.EdgeVertices(edge) != right.EdgeVertices(edge) ||
            left.EdgeTriangles(edge) != right.EdgeTriangles(edge)) {
            return false;
        }
    }

    for (const uint32 triangle : left.Triangles()) {
        if (!right.IsTriangle(triangle) ||
            left.TriangleVertices(triangle) != right.TriangleVertices(triangle) ||
            left.TriangleEdges(triangle) != right.TriangleEdges(triangle)) {
            return false;
        }
    }

    return true;
}

uint32 AddPoint(DynamicMesh& mesh, double x, double y, double z) noexcept {
    auto added = mesh.AddVertex(Vec3d(x, y, z));
    CHECK(added);
    return added ? added.Value() : InvalidMeshId;
}

uint32 AddFace(DynamicMesh& mesh, uint32 a, uint32 b, uint32 c) noexcept {
    uint32 triangle = InvalidMeshId;
    CHECK(mesh.AddTriangle({{a, b, c}}, triangle) == MeshEditStatus::Ok);
    return triangle;
}

void BuildGrid(DynamicMesh& mesh, uint32 columns, uint32 rows) noexcept {
    for (uint32 y = 0; y <= rows; ++y) {
        for (uint32 x = 0; x <= columns; ++x) {
            (void)AddPoint(mesh, x, y, 0.0);
        }
    }

    const uint32 stride = columns + 1;
    for (uint32 y = 0; y < rows; ++y) {
        for (uint32 x = 0; x < columns; ++x) {
            const uint32 corner = y * stride + x;
            (void)AddFace(mesh, corner, corner + stride, corner + 1);
            (void)AddFace(mesh, corner + 1, corner + stride, corner + stride + 1);
        }
    }
}

void BuildTetrahedron(DynamicMesh& mesh) noexcept {
    (void)AddPoint(mesh, 0, 0, 0);
    (void)AddPoint(mesh, 1, 0, 0);
    (void)AddPoint(mesh, 0, 1, 0);
    (void)AddPoint(mesh, 0, 0, 1);
    (void)AddFace(mesh, 0, 1, 2);
    (void)AddFace(mesh, 0, 3, 1);
    (void)AddFace(mesh, 0, 2, 3);
    (void)AddFace(mesh, 1, 3, 2);
}

void BuildOctahedron(DynamicMesh& mesh) noexcept {
    (void)AddPoint(mesh, 0, 0, 1);
    (void)AddPoint(mesh, 0, 0, -1);
    (void)AddPoint(mesh, 1, 0, 0);
    (void)AddPoint(mesh, 0, 1, 0);
    (void)AddPoint(mesh, -1, 0, 0);
    (void)AddPoint(mesh, 0, -1, 0);
    for (uint32 side = 0; side < 4; ++side) {
        const uint32 current = 2 + side;
        const uint32 next = 2 + (side + 1) % 4;
        (void)AddFace(mesh, 0, next, current);
        (void)AddFace(mesh, 1, current, next);
    }
}

void BuildFan(DynamicMesh& mesh, uint32 triangles, bool closed) noexcept {
    (void)AddPoint(mesh, 0, 0, 0);
    const uint32 rim = closed ? triangles : triangles + 1;
    for (uint32 index = 0; index < rim; ++index) {
        const double angle = math::TwoPi<double> * index / rim;
        (void)AddPoint(mesh, math::Cos(angle), math::Sin(angle), 0.0);
    }

    for (uint32 index = 0; index < triangles; ++index) {
        (void)AddFace(mesh, 0, 1 + (index + 1) % rim, 1 + index);
    }
}

} // namespace rocks::dynamic_mesh_test
