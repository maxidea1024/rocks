// 모서리를 접는 시험이다(Docs/Design/DynamicMesh 5.4절).
#include "DynamicMeshFailures.h"
#include "DynamicMeshTestSupport.h"

#include <TestSupport/Test.h>

using namespace rocks;

namespace dynamic_mesh_collapse_tests_file {

using namespace rocks::dynamic_mesh_test;

constexpr MeshCollapseOptions Strict{};
constexpr MeshCollapseOptions Everything{
    .allowHoleCollapse = true, .allowBoundaryBridge = true, .allowTetrahedronCollapse = true};

// 판정과 접기가 같은 까닭으로 거부하고 메시가 그대로인지다.
void CheckRefused(DynamicMesh& mesh, uint32 keep, uint32 remove, const MeshCollapseOptions& options,
                  MeshEditStatus expected) noexcept {
    const uint64 version = mesh.ShapeVersion();
    MeshEdgeCollapse collapse;
    CHECK(mesh.CanCollapseEdge(keep, remove, options) == expected);
    CHECK(mesh.CollapseEdge(keep, remove, 0.5, options, collapse) == expected);
    CHECK(collapse.keptVertex == InvalidMeshId && mesh.ShapeVersion() == version);
    CHECK(IsSound(mesh));
}

TEST(DynamicMeshCollapse_CollapsesAnInnerEdge) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildOctahedron(mesh);
    const Vec3d top = mesh.Position(0);
    const Vec3d side = mesh.Position(2);
    const uint32 edge = mesh.FindEdge(0, 2);
    const MeshIndexPair triangles = mesh.EdgeTriangles(edge);
    REQUIRE(mesh.CanCollapseEdge(0, 2, Strict) == MeshEditStatus::Ok);
    MeshEdgeCollapse collapse;
    REQUIRE(mesh.CollapseEdge(0, 2, 0.25, Strict, collapse) == MeshEditStatus::Ok);
    CHECK(IsSound(mesh) && mesh.IsClosed());
    CHECK(mesh.VertexCount() == 5 && mesh.EdgeCount() == 9 && mesh.TriangleCount() == 6);
    CHECK(collapse.keptVertex == 0 && collapse.removedVertex == 2 && collapse.t == 0.25);
    CHECK(collapse.removedEdge == edge && collapse.removedTriangles == triangles);
    CHECK(!mesh.IsVertex(2) && !mesh.IsTriangle(triangles[0]) && !mesh.IsTriangle(triangles[1]));
    CHECK(collapse.opposingVertices.Contains(3) && collapse.opposingVertices.Contains(5));
    for (uint32 end = 0; end < 2; ++end) {
        CHECK(collapse.keptEdges[end] == mesh.FindEdge(0, collapse.opposingVertices[end]));
        CHECK(mesh.IsEdge(collapse.keptEdges[end]));
    }

    CHECK(Distance(mesh.Position(0), top * 0.75 + side * 0.25) < 1.0e-12);
}

TEST(DynamicMeshCollapse_CollapsesABoundaryEdge) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 2, 1);
    // 삼각형 [0, 3, 1]의 바깥 모서리다.
    MeshEdgeCollapse collapse;
    REQUIRE(mesh.CollapseEdge(3, 0, 1.0, Strict, collapse) == MeshEditStatus::Ok);
    CHECK(IsSound(mesh) && mesh.TriangleCount() == 3 && mesh.VertexCount() == 5);
    CHECK(mesh.Position(3) == Vec3d(0, 0, 0));
    CHECK(collapse.removedTriangles[1] == InvalidMeshId);
    CHECK(collapse.opposingVertices[0] == 1 && collapse.opposingVertices[1] == InvalidMeshId);
    CHECK(collapse.keptEdges[0] == mesh.FindEdge(1, 3) && collapse.keptEdges[1] == InvalidMeshId);
}

TEST(DynamicMeshCollapse_RefusesBadArguments) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 2, 2);
    CheckRefused(mesh, 0, 77, Strict, MeshEditStatus::NotAVertex);
    CheckRefused(mesh, 0, 8, Strict, MeshEditStatus::NotAnEdge);
    CheckRefused(mesh, 4, 4, Strict, MeshEditStatus::NotAnEdge);
    MeshEdgeCollapse collapse;
    CHECK(mesh.CollapseEdge(4, 1, 1.5, Strict, collapse) == MeshEditStatus::InvalidValue);
    CHECK(mesh.CollapseEdge(4, 1, platform::PlatformMath::QuietNaN<double>(), Strict, collapse) ==
          MeshEditStatus::InvalidValue);
}

TEST(DynamicMeshCollapse_RefusesToLoseAWholePiece) {
    SystemAllocator allocator;
    DynamicMesh triangle(allocator);
    BuildFan(triangle, 1, false);
    CheckRefused(triangle, 0, 1, Everything, MeshEditStatus::CollapsesComponent);
    // 부채꼴의 삼각형은 [0, 2, 1]이다. 뒷면을 붙인다.
    (void)AddFace(triangle, 0, 1, 2);
    CheckRefused(triangle, 0, 1, Everything, MeshEditStatus::CollapsesComponent);

    DynamicMesh quad(allocator);
    BuildGrid(quad, 1, 1);
    CheckRefused(quad, 1, 2, Everything, MeshEditStatus::CollapsesComponent);
}

TEST(DynamicMeshCollapse_TetrahedronNeedsAnOption) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildTetrahedron(mesh);
    MeshCollapseOptions options = Everything;
    options.allowTetrahedronCollapse = false;
    CheckRefused(mesh, 0, 1, options, MeshEditStatus::CollapsesComponent);
    // 한 끝에 다른 삼각형이 붙어 있어도 어느 쪽을 남기든 답이 같다.
    const uint32 lone = AddFace(mesh, 1, AddPoint(mesh, 5, 0, 0), AddPoint(mesh, 5, 1, 0));
    CheckRefused(mesh, 0, 1, options, MeshEditStatus::CollapsesComponent);
    CheckRefused(mesh, 1, 0, options, MeshEditStatus::CollapsesComponent);
    REQUIRE(mesh.RemoveTriangle(lone) == MeshEditStatus::Ok);
    options = Strict;
    options.allowTetrahedronCollapse = true;
    MeshEdgeCollapse collapse;
    REQUIRE(mesh.CollapseEdge(0, 1, 0.5, options, collapse) == MeshEditStatus::Ok);
    CHECK(IsSound(mesh) && mesh.IsClosed());
    CHECK(mesh.VertexCount() == 3 && mesh.EdgeCount() == 3 && mesh.TriangleCount() == 2);
}

TEST(DynamicMeshCollapse_OpenTetrahedronNeedsAnOption) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildTetrahedron(mesh);
    REQUIRE(mesh.RemoveTriangle(mesh.FindTriangle(0, 1, 2)) == MeshEditStatus::Ok);
    MeshCollapseOptions options = Everything;
    options.allowTetrahedronCollapse = false;
    CheckRefused(mesh, 0, 1, options, MeshEditStatus::CollapsesComponent);
    CheckRefused(mesh, 1, 0, options, MeshEditStatus::CollapsesComponent);
    options = Everything;
    options.allowHoleCollapse = false;
    CheckRefused(mesh, 0, 1, options, MeshEditStatus::InvalidNeighborhood);
    MeshEdgeCollapse collapse;
    REQUIRE(mesh.CollapseEdge(0, 1, 0.5, Everything, collapse) == MeshEditStatus::Ok);
    CHECK(IsSound(mesh) && mesh.IsClosed() && mesh.TriangleCount() == 2);
}

TEST(DynamicMeshCollapse_RefusesToTwistAHole) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    for (uint32 point = 0; point < 7; ++point) {
        (void)AddPoint(mesh, point, point * point, 0);
    }

    // 모서리 0–1과 정점 3이 구멍을 둘러싸지만 3으로 가는 두 모서리가 모두 3으로 들어간다.
    (void)AddFace(mesh, 0, 1, 2);
    (void)AddFace(mesh, 1, 4, 2);
    const uint32 first = AddFace(mesh, 0, 3, 5);
    (void)AddFace(mesh, 1, 3, 6);
    CheckRefused(mesh, 0, 1, Everything, MeshEditStatus::OrientationMismatch);
    REQUIRE(mesh.ReverseTriangle(first) == MeshEditStatus::Ok);
    CHECK(mesh.CanCollapseEdge(0, 1, Everything) == MeshEditStatus::Ok);
}

TEST(DynamicMeshCollapse_RefusesFoldingTriangles) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    // 삼각기둥 둘레에 위아래 꼭짓점을 붙인 쌍뿔이다. 둘레의 셋째 정점도 두 끝을 모두 안다.
    for (uint32 point = 0; point < 5; ++point) {
        (void)AddPoint(mesh, point, point * point, point * point * point);
    }

    for (uint32 side = 0; side < 3; ++side) {
        const uint32 next = (side + 1) % 3;
        (void)AddFace(mesh, side, next, 3);
        (void)AddFace(mesh, next, side, 4);
    }

    REQUIRE(mesh.IsClosed());
    CheckRefused(mesh, 0, 1, Everything, MeshEditStatus::InvalidNeighborhood);
    CHECK(mesh.CanCollapseEdge(0, 3, Strict) == MeshEditStatus::Ok);
}

TEST(DynamicMeshCollapse_HoleNeedsAnOption) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildOctahedron(mesh);
    REQUIRE(mesh.RemoveTriangle(mesh.FindTriangle(0, 2, 3)) == MeshEditStatus::Ok);
    MeshCollapseOptions options = Everything;
    options.allowHoleCollapse = false;
    CheckRefused(mesh, 0, 2, options, MeshEditStatus::InvalidNeighborhood);
    options = Strict;
    options.allowHoleCollapse = true;
    MeshEdgeCollapse collapse;
    REQUIRE(mesh.CollapseEdge(0, 2, 0.5, options, collapse) == MeshEditStatus::Ok);
    CHECK(IsSound(mesh) && mesh.IsClosed());
    CHECK(mesh.VertexCount() == 5 && mesh.EdgeCount() == 9 && mesh.TriangleCount() == 6);
}

TEST(DynamicMeshCollapse_BoundaryBridgeNeedsAnOption) {
    SystemAllocator allocator;
    MeshCollapseOptions refusing = Everything;
    refusing.allowBoundaryBridge = false;
    MeshCollapseOptions allowing = Strict;
    allowing.allowBoundaryBridge = true;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 2, 1);
    CheckRefused(mesh, 1, 4, refusing, MeshEditStatus::InvalidNeighborhood);
    MeshEdgeCollapse collapse;
    REQUIRE(mesh.CollapseEdge(1, 4, 0.5, allowing, collapse) == MeshEditStatus::Ok);
    CHECK(IsSound(mesh) && mesh.TriangleCount() == 2 && mesh.VertexCount() == 5);
    CHECK(mesh.IsBowtieVertex(1));

    // 한쪽 삼각형의 나머지 두 모서리가 경계면 셋째 정점도 없어진다.
    DynamicMesh corner(allocator);
    BuildGrid(corner, 2, 1);
    REQUIRE(corner.CollapseEdge(1, 3, 0.0, allowing, collapse) == MeshEditStatus::Ok);
    CHECK(IsSound(corner) && corner.TriangleCount() == 2 && corner.VertexCount() == 4);
    CHECK(!corner.IsVertex(0));
    const uint32 lost = collapse.opposingVertices[0] == 0 ? 0 : 1;
    CHECK(collapse.opposingVertices[lost] == 0 && collapse.opposingVertices[1 - lost] == 4);
    CHECK(collapse.keptEdges[lost] == InvalidMeshId);
    CHECK(collapse.keptEdges[1 - lost] == corner.FindEdge(1, 4));
}

TEST(DynamicMeshCollapse_NeverAllocates) {
    CheckFailures(
        0, [](DynamicMesh& mesh) noexcept { BuildOctahedron(mesh); },
        [](DynamicMesh& mesh) noexcept {
            MeshEdgeCollapse collapse;
            const MeshEditStatus status = mesh.CollapseEdge(0, 2, 0.5, Strict, collapse);
            CHECK(status == MeshEditStatus::Ok);
            return ToErrorCode(status);
        });
}

} // namespace dynamic_mesh_collapse_tests_file
