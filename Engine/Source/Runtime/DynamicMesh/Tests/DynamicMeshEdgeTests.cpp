// 모서리를 나누고 돌리고 삼각형을 찌르는 시험이다(Docs/Design/DynamicMesh 5.4절).
#include "DynamicMeshFailures.h"
#include "DynamicMeshTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <TestSupport/Test.h>

using namespace rocks;

namespace dynamic_mesh_edge_tests_file {

using namespace rocks::dynamic_mesh_test;

TEST(DynamicMeshEdge_SplitsAnInnerEdge) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    // 삼각형 0은 [0, 2, 1], 1은 [1, 2, 3]이다.
    BuildGrid(mesh, 1, 1);
    const uint32 edge = mesh.FindEdge(1, 2);
    const uint64 version = mesh.TopologyVersion();
    MeshEdgeSplit split;
    REQUIRE(mesh.SplitEdge(edge, 0.25, split) == MeshEditStatus::Ok);
    CHECK(IsSound(mesh) && mesh.TopologyVersion() == version + 1);
    CHECK(mesh.VertexCount() == 5 && mesh.EdgeCount() == 8 && mesh.TriangleCount() == 4);
    CHECK(split.edge == edge && split.t == 0.25 && split.newVertex == 4);
    CHECK((split.vertices == MeshIndexPair{{1, 2}}));
    // 정점 1은 (1, 0), 2는 (0, 1)이다.
    CHECK(mesh.Position(4) == Vec3d(0.75, 0.25, 0));
    CHECK(mesh.FindEdge(1, 4) == edge && mesh.FindEdge(4, 2) == split.newEdge);
    CHECK((split.triangles == MeshIndexPair{{0, 1}}));
    CHECK((split.opposingVertices == MeshIndexPair{{0, 3}}));
    for (uint32 side = 0; side < 2; ++side) {
        CHECK(split.newSpokes[side] == mesh.FindEdge(4, split.opposingVertices[side]));
    }

    CHECK((mesh.TriangleVertices(0) == MeshIndexTriple{{0, 4, 1}}));
    CHECK((mesh.TriangleVertices(split.newTriangles[0]) == MeshIndexTriple{{0, 2, 4}}));
    CHECK((mesh.TriangleVertices(1) == MeshIndexTriple{{1, 4, 3}}));
    CHECK((mesh.TriangleVertices(split.newTriangles[1]) == MeshIndexTriple{{4, 2, 3}}));
}

TEST(DynamicMeshEdge_SplitsABoundaryEdgeAndReusesIds) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    // 새 정점이 가장 작은 번호를 다시 쓰게 한다. 모서리의 두 정점 차례가 뒤집힌다.
    const uint32 spare = AddPoint(mesh, 0, 0, 0);
    const uint32 a = AddPoint(mesh, 1, 0, 0);
    const uint32 b = AddPoint(mesh, 0, 1, 0);
    const uint32 c = AddPoint(mesh, 0, 0, 1);
    const uint32 triangle = AddFace(mesh, a, b, c);
    REQUIRE(mesh.RemoveVertex(spare) == MeshEditStatus::Ok);
    MeshEdgeSplit split;
    REQUIRE(mesh.SplitEdge(mesh.FindEdge(b, c), 1.0, split) == MeshEditStatus::Ok);
    CHECK(IsSound(mesh) && split.newVertex == spare);
    CHECK(mesh.Position(spare) == mesh.Position(c));
    CHECK(split.triangles[1] == InvalidMeshId && split.newTriangles[1] == InvalidMeshId);
    CHECK(split.opposingVertices[0] == a && split.opposingVertices[1] == InvalidMeshId);
    CHECK(split.newSpokes[1] == InvalidMeshId);
    CHECK((mesh.TriangleVertices(triangle) == MeshIndexTriple{{a, b, spare}}));
    CHECK((mesh.TriangleVertices(split.newTriangles[0]) == MeshIndexTriple{{a, spare, c}}));
    CHECK(mesh.EdgeCount() == 5 && !mesh.IsBoundaryEdge(split.newSpokes[0]));
}

TEST(DynamicMeshEdge_SplitKeepsEachTrianglesOrientation) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 1, 1);
    REQUIRE(mesh.ReverseTriangle(1) == MeshEditStatus::Ok);
    const Vec3d first = mesh.TriangleNormal(0);
    const Vec3d second = mesh.TriangleNormal(1);
    CHECK(Dot(first, second) < 0.0);
    MeshEdgeSplit split;
    REQUIRE(mesh.SplitEdge(mesh.FindEdge(1, 2), 0.5, split) == MeshEditStatus::Ok);
    CHECK(IsSound(mesh));
    CHECK(Dot(mesh.TriangleNormal(split.triangles[0]), first) > 0.9);
    CHECK(Dot(mesh.TriangleNormal(split.newTriangles[0]), first) > 0.9);
    CHECK(Dot(mesh.TriangleNormal(split.triangles[1]), second) > 0.9);
    CHECK(Dot(mesh.TriangleNormal(split.newTriangles[1]), second) > 0.9);
}

TEST(DynamicMeshEdge_RefusesBadSplits) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 1, 1);
    const uint64 version = mesh.ShapeVersion();
    MeshEdgeSplit split;
    CHECK(mesh.SplitEdge(77, 0.5, split) == MeshEditStatus::NotAnEdge);
    for (const double t : {-0.1, 1.1, platform::PlatformMath::QuietNaN<double>()}) {
        CHECK(mesh.SplitEdge(0, t, split) == MeshEditStatus::InvalidValue);
    }

    CHECK(split.edge == InvalidMeshId && mesh.ShapeVersion() == version);

    DynamicMesh sheet(allocator);
    // 부채꼴의 삼각형은 [0, 2, 1]이다. 뒷면을 붙인다.
    BuildFan(sheet, 1, false);
    (void)AddFace(sheet, 0, 1, 2);
    CHECK(sheet.SplitEdge(0, 0.5, split) == MeshEditStatus::InvalidNeighborhood);
    MeshEdgeFlip flip;
    CHECK(sheet.FlipEdge(0, flip) == MeshEditStatus::InvalidNeighborhood);
    CHECK(IsSound(sheet));
}

TEST(DynamicMeshEdge_FlipsThereAndBack) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 1, 1);
    const uint32 edge = mesh.FindEdge(1, 2);
    const Vec3d normal = mesh.TriangleNormal(0);
    MeshEdgeFlip flip;
    REQUIRE(mesh.FlipEdge(edge, flip) == MeshEditStatus::Ok);
    CHECK(IsSound(mesh) && mesh.EdgeCount() == 5);
    CHECK(flip.edge == edge && mesh.FindEdge(0, 3) == edge);
    CHECK((flip.oldVertices == MeshIndexPair{{2, 1}}));
    CHECK((flip.newVertices == MeshIndexPair{{0, 3}}));
    CHECK((flip.triangles == MeshIndexPair{{0, 1}}));
    // t0 = [c, d, b], t1 = [d, c, a]이고 a = 2, b = 1, c = 0, d = 3이다.
    CHECK((mesh.TriangleVertices(0) == MeshIndexTriple{{0, 3, 1}}));
    CHECK((mesh.TriangleVertices(1) == MeshIndexTriple{{3, 0, 2}}));
    CHECK(Dot(mesh.TriangleNormal(0), normal) > 0.9 && Dot(mesh.TriangleNormal(1), normal) > 0.9);

    REQUIRE(mesh.FlipEdge(edge, flip) == MeshEditStatus::Ok);
    CHECK(IsSound(mesh) && mesh.FindEdge(1, 2) == edge);
    CHECK(mesh.FindTriangle(0, 1, 2) != InvalidMeshId);
    CHECK(mesh.FindTriangle(1, 2, 3) != InvalidMeshId);
}

TEST(DynamicMeshEdge_RefusesBadFlips) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 1, 1);
    MeshEdgeFlip flip;
    CHECK(mesh.FlipEdge(77, flip) == MeshEditStatus::NotAnEdge);
    CHECK(mesh.FlipEdge(mesh.FindEdge(0, 1), flip) == MeshEditStatus::IsBoundaryEdge);
    REQUIRE(mesh.ReverseTriangle(0) == MeshEditStatus::Ok);
    CHECK(mesh.FlipEdge(mesh.FindEdge(1, 2), flip) == MeshEditStatus::OrientationMismatch);

    // 사면체의 건너편 두 정점은 이미 이어져 있다.
    DynamicMesh solid(allocator);
    BuildTetrahedron(solid);
    CHECK(solid.FlipEdge(0, flip) == MeshEditStatus::EdgeExists);
    CHECK(flip.edge == InvalidMeshId && IsSound(solid));
}

TEST(DynamicMeshEdge_PokesATriangle) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildTetrahedron(mesh);
    const MeshIndexTriple corners = mesh.TriangleVertices(0);
    const Vec3d normal = mesh.TriangleNormal(0);
    MeshTrianglePoke poke;
    REQUIRE(mesh.PokeTriangle(0, Vec3d(0.5, 0.25, 0.25), poke) == MeshEditStatus::Ok);
    CHECK(IsSound(mesh) && mesh.IsClosed());
    CHECK(mesh.VertexCount() == 5 && mesh.EdgeCount() == 9 && mesh.TriangleCount() == 6);
    CHECK(poke.triangle == 0 && poke.vertices == corners && poke.newVertex == 4);
    const Vec3d expected = mesh.Position(corners[0]) * 0.5 + mesh.Position(corners[1]) * 0.25 +
                           mesh.Position(corners[2]) * 0.25;
    CHECK(Distance(mesh.Position(4), expected) < 1.0e-12);
    CHECK((mesh.TriangleVertices(0) == MeshIndexTriple{{corners[0], corners[1], 4}}));
    CHECK((mesh.TriangleVertices(poke.newTriangles[0]) ==
           MeshIndexTriple{{corners[1], corners[2], 4}}));
    CHECK((mesh.TriangleVertices(poke.newTriangles[1]) ==
           MeshIndexTriple{{corners[2], corners[0], 4}}));
    for (uint32 corner = 0; corner < 3; ++corner) {
        CHECK(poke.newEdges[corner] == mesh.FindEdge(corners[corner], 4));
    }

    for (const uint32 triangle : mesh.VertexTriangles(4)) {
        CHECK(Dot(mesh.TriangleNormal(triangle), normal) > 0.999);
    }

    const uint64 version = mesh.ShapeVersion();
    CHECK(mesh.PokeTriangle(77, Vec3d(1, 0, 0), poke) == MeshEditStatus::NotATriangle);
    CHECK(mesh.PokeTriangle(0, Vec3d(0.5, 0.5, 0.5), poke) == MeshEditStatus::InvalidValue);
    CHECK(mesh.PokeTriangle(0, Vec3d(-0.5, 0.75, 0.75), poke) == MeshEditStatus::InvalidValue);
    CHECK(mesh.ShapeVersion() == version);
}

TEST(DynamicMeshEdge_PokeStaysOnATriangleFarAway) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    constexpr double Far = 1.0e9;
    (void)AddPoint(mesh, Far, Far, Far);
    (void)AddPoint(mesh, Far + 3, Far, Far);
    (void)AddPoint(mesh, Far, Far + 3, Far);
    const uint32 triangle = AddFace(mesh, 0, 1, 2);
    MeshTrianglePoke poke;
    // 합이 1에서 받아들이는 만큼 어긋난 무게다.
    REQUIRE(mesh.PokeTriangle(triangle, Vec3d(0.3333333, 0.3333333, 0.3333333), poke) ==
            MeshEditStatus::Ok);
    CHECK(Distance(mesh.Position(poke.newVertex), Vec3d(Far + 1, Far + 1, Far)) < 1.0e-6);
    CHECK(math::Abs(poke.weights.x + poke.weights.y + poke.weights.z - 1.0) < 1.0e-15);
}

TEST(DynamicMeshEdge_PokeReadsWeightsBeforeGrowing) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    (void)AddPoint(mesh, 0.5, 0.25, 0.25);
    (void)AddPoint(mesh, 1, 0, 0);
    (void)AddPoint(mesh, 0, 1, 0);
    const uint32 triangle = AddFace(mesh, 0, 1, 2);
    MakeTight(mesh);
    // 정점의 위치를 그대로 무게로 준다. 자리를 늘리면 그 정점이 옮겨 간다.
    MeshTrianglePoke poke;
    REQUIRE(mesh.PokeTriangle(triangle, mesh.Position(0), poke) == MeshEditStatus::Ok);
    CHECK(poke.weights == Vec3d(0.5, 0.25, 0.25) && IsSound(mesh));
    CHECK(Distance(mesh.Position(poke.newVertex), Vec3d(0.5, 0.375, 0.125)) < 1.0e-12);
}

TEST(DynamicMeshEdge_WorksWithSparseIds) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    REQUIRE(mesh.InsertVertex(1000, Vec3d(0, 0, 0)) == MeshEditStatus::Ok);
    REQUIRE(mesh.InsertVertex(2000, Vec3d(1, 0, 0)) == MeshEditStatus::Ok);
    REQUIRE(mesh.InsertVertex(500, Vec3d(0, 1, 0)) == MeshEditStatus::Ok);
    REQUIRE(mesh.InsertTriangle(300, {{1000, 2000, 500}}) == MeshEditStatus::Ok);
    MeshEdgeSplit split;
    REQUIRE(mesh.SplitEdge(mesh.FindEdge(1000, 2000), 0.5, split) == MeshEditStatus::Ok);
    CHECK(IsSound(mesh) && mesh.Position(split.newVertex) == Vec3d(0.5, 0, 0));
    MeshTrianglePoke poke;
    REQUIRE(mesh.PokeTriangle(300, Vec3d(0.5, 0.25, 0.25), poke) == MeshEditStatus::Ok);
    CHECK(IsSound(mesh) && mesh.TriangleCount() == 4 && mesh.VertexCount() == 5);
    const uint32 moved[1] = {300};
    MeshVertexSplit parted;
    REQUIRE(mesh.SplitVertex(poke.newVertex, Span<const uint32>(moved, 1), parted) ==
            MeshEditStatus::Ok);
    CHECK(IsSound(mesh) && mesh.VertexTriangleCount(parted.newVertex) == 1);
    MeshVertexMerge merge;
    REQUIRE(mesh.MergeVertices(parted.newVertex, poke.newVertex, 0.0, {}, merge) ==
            MeshEditStatus::Ok);
    CHECK(IsSound(mesh) && merge.kind == MeshVertexMergeKind::EdgesMerged);
    CHECK(mesh.VertexTriangleCount(parted.newVertex) == 3);
}

TEST(DynamicMeshEdge_OutOfMemoryChangesNothing) {
    const auto build = [](DynamicMesh& mesh) noexcept { BuildGrid(mesh, 1, 1); };
    CheckFailures(3, build, [](DynamicMesh& mesh) noexcept {
        MeshEdgeSplit split;
        const MeshEditStatus status = mesh.SplitEdge(mesh.FindEdge(1, 2), 0.5, split);
        CHECK((status == MeshEditStatus::Ok) == (split.newVertex != InvalidMeshId));
        return ToErrorCode(status);
    });
    CheckFailures(3, build, [](DynamicMesh& mesh) noexcept {
        MeshTrianglePoke poke;
        const MeshEditStatus status = mesh.PokeTriangle(0, Vec3d(0.5, 0.25, 0.25), poke);
        CHECK((status == MeshEditStatus::Ok) == (poke.newVertex != InvalidMeshId));
        return ToErrorCode(status);
    });
    // 돌리기는 할당하지 않는다.
    CheckFailures(0, build, [](DynamicMesh& mesh) noexcept {
        MeshEdgeFlip flip;
        const MeshEditStatus status = mesh.FlipEdge(mesh.FindEdge(1, 2), flip);
        CHECK(status == MeshEditStatus::Ok);
        return ToErrorCode(status);
    });
}

} // namespace dynamic_mesh_edge_tests_file
