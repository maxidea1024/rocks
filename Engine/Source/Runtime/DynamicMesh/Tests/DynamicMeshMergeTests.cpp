// 모서리와 정점을 합치고 정점을 나누는 시험이다(Docs/Design/DynamicMesh 5.4절).
#include "DynamicMeshFailures.h"
#include "DynamicMeshTestSupport.h"

#include <Core/Containers/Array.h>
#include <TestSupport/Test.h>

using namespace rocks;

namespace dynamic_mesh_merge_tests_file {

using namespace rocks::dynamic_mesh_test;

constexpr MeshEdgeMergeOptions Checked{};

// 정점 1–3과 4–6에서 맞닿지만 이어지지 않은 두 사각형이다. 왼쪽은 정점 0–3, 오른쪽은 4–7이다.
void BuildCrack(DynamicMesh& mesh) noexcept {
    BuildGrid(mesh, 1, 1);
    SystemAllocator allocator;
    DynamicMesh right(allocator);
    BuildGrid(right, 1, 1);
    for (const uint32 vertex : right.Vertices()) {
        const Vec3d moved = right.Position(vertex) + Vec3d(1, 0, 0);
        CHECK(right.SetPosition(vertex, moved) == MeshEditStatus::Ok);
    }

    MeshAppendOffsets offsets;
    CHECK(mesh.Append(right, offsets));
    CHECK(offsets.vertex == 4);
}

void CheckMergeRefused(DynamicMesh& mesh, uint32 keep, uint32 discard, MeshEditStatus expected,
                       const MeshEdgeMergeOptions& options = Checked) noexcept {
    const uint64 version = mesh.ShapeVersion();
    MeshEdgeMerge merge;
    CHECK(mesh.MergeEdges(keep, discard, 0.5, options, merge) == expected);
    CHECK(merge.keptEdge == InvalidMeshId && mesh.ShapeVersion() == version && IsSound(mesh));
}

TEST(DynamicMeshMerge_ClosesACrack) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildCrack(mesh);
    REQUIRE(mesh.SetPosition(6, Vec3d(1, 2, 0)) == MeshEditStatus::Ok);
    const uint32 keep = mesh.FindEdge(1, 3);
    const uint32 discard = mesh.FindEdge(4, 6);
    MeshEdgeMerge merge;
    REQUIRE(mesh.MergeEdges(keep, discard, 0.25, Checked, merge) == MeshEditStatus::Ok);
    CHECK(IsSound(mesh));
    CHECK(mesh.VertexCount() == 6 && mesh.EdgeCount() == 9 && mesh.TriangleCount() == 4);
    CHECK(merge.keptEdge == keep && merge.removedEdge == discard && !mesh.IsEdge(discard));
    CHECK(!mesh.IsBoundaryEdge(keep) && merge.t == 0.25);
    const uint32 low = merge.keptVertices[0] == 1 ? 0 : 1;
    CHECK(merge.keptVertices[low] == 1 && merge.removedVertices[low] == 4);
    CHECK(merge.keptVertices[1 - low] == 3 && merge.removedVertices[1 - low] == 6);
    CHECK(mesh.Position(1) == Vec3d(1, 0, 0) && mesh.Position(3) == Vec3d(1, 1.25, 0));
}

TEST(DynamicMeshMerge_ChecksTheDirection) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildCrack(mesh);
    // 오른쪽 사각형의 먼 변은 반대로 돈다. 붙이려면 사각형이 뒤집혀야 한다.
    const uint32 keep = mesh.FindEdge(1, 3);
    const uint32 back = mesh.FindEdge(5, 7);
    CheckMergeRefused(mesh, keep, back, MeshEditStatus::OrientationMismatch);
    MeshEdgeMergeOptions options;
    options.checkPositions = false;
    MeshEdgeMerge merge;
    REQUIRE(mesh.MergeEdges(keep, back, 0.0, options, merge) == MeshEditStatus::Ok);
    CHECK(IsSound(mesh) && mesh.VertexCount() == 6);
}

TEST(DynamicMeshMerge_RefusesBadEdges) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildCrack(mesh);
    const uint32 keep = mesh.FindEdge(1, 3);
    CheckMergeRefused(mesh, keep, 77, MeshEditStatus::NotAnEdge);
    CheckMergeRefused(mesh, 77, keep, MeshEditStatus::NotAnEdge);
    CheckMergeRefused(mesh, keep, mesh.FindEdge(5, 6), MeshEditStatus::NotABoundaryEdge);
    CheckMergeRefused(mesh, keep, keep, MeshEditStatus::InvalidNeighborhood);
    // 한 사각형의 마주 보는 두 변은 짝이 모서리로 이어져 있다.
    CheckMergeRefused(mesh, keep, mesh.FindEdge(0, 2), MeshEditStatus::InvalidNeighborhood);
    MeshEdgeMerge merge;
    CHECK(mesh.MergeEdges(keep, mesh.FindEdge(4, 6), 2.0, Checked, merge) ==
          MeshEditStatus::InvalidValue);

    // 붙이면 두 삼각형이 같은 세 정점을 쓴다.
    DynamicMesh fold(allocator);
    for (uint32 point = 0; point < 5; ++point) {
        (void)AddPoint(fold, point, point * point, 0);
    }

    (void)AddFace(fold, 0, 1, 2);
    (void)AddFace(fold, 4, 3, 2);
    MeshEdgeMergeOptions options;
    options.checkPositions = false;
    CheckMergeRefused(fold, fold.FindEdge(0, 1), fold.FindEdge(3, 4),
                      MeshEditStatus::InvalidNeighborhood, options);
}

TEST(DynamicMeshMerge_ZipsEdgesThatShareAVertex) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildOctahedron(mesh);
    // 이웃한 두 삼각형을 떼면 네모 구멍 0-3-2-5가 남는다.
    REQUIRE(mesh.RemoveTriangle(mesh.FindTriangle(0, 2, 3)) == MeshEditStatus::Ok);
    REQUIRE(mesh.RemoveTriangle(mesh.FindTriangle(0, 2, 5)) == MeshEditStatus::Ok);
    MeshEdgeMergeOptions options;
    options.checkPositions = false;
    // 3과 5는 구멍 밖의 모서리로도 1과 4에 이어져 있다.
    CheckMergeRefused(mesh, mesh.FindEdge(0, 3), mesh.FindEdge(0, 5),
                      MeshEditStatus::InvalidNeighborhood, options);
    // 0과 2를 합치면 반대편의 두 모서리도 함께 붙는다.
    MeshEdgeMerge merge;
    REQUIRE(mesh.MergeEdges(mesh.FindEdge(0, 3), mesh.FindEdge(2, 3), 0.5, options, merge) ==
            MeshEditStatus::Ok);
    CHECK(IsSound(mesh) && mesh.IsClosed());
    CHECK(mesh.VertexCount() == 5 && mesh.EdgeCount() == 9 && mesh.TriangleCount() == 6);
    const uint32 shared = merge.keptVertices[0] == 3 ? 0 : 1;
    CHECK(merge.keptVertices[shared] == 3 && merge.removedVertices[shared] == InvalidMeshId);
    CHECK(merge.keptVertices[1 - shared] == 0 && merge.removedVertices[1 - shared] == 2);
}

TEST(DynamicMeshMerge_VerticesPickTheRightEdit) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildCrack(mesh);
    MeshVertexMerge merge;
    CHECK(mesh.MergeVertices(1, 1, 0.5, {}, merge) == MeshEditStatus::InvalidValue);
    CHECK(mesh.MergeVertices(1, 4, -1.0, {}, merge) == MeshEditStatus::InvalidValue);
    CHECK(mesh.MergeVertices(1, 77, 0.5, {}, merge) == MeshEditStatus::NotAVertex);
    CHECK(merge.keptVertex == InvalidMeshId);

    // 떨어진 두 정점이다. 한 정점에서만 만난다.
    REQUIRE(mesh.MergeVertices(1, 4, 0.5, {}, merge) == MeshEditStatus::Ok);
    CHECK(IsSound(mesh) && merge.kind == MeshVertexMergeKind::VerticesJoined);
    CHECK(merge.keptVertex == 1 && merge.removedVertex == 4 && mesh.IsBowtieVertex(1));

    // 이제 3과 6은 정점 1을 함께 안다. 두 모서리가 붙는다.
    REQUIRE(mesh.MergeVertices(3, 6, 0.0, {}, merge) == MeshEditStatus::Ok);
    CHECK(IsSound(mesh) && merge.kind == MeshVertexMergeKind::EdgesMerged);
    CHECK(mesh.VertexCount() == 6 && mesh.EdgeCount() == 9 && !mesh.IsBowtieVertex(1));
    CHECK(!mesh.IsBoundaryEdge(mesh.FindEdge(1, 3)));

    // 이어진 두 정점은 접는다.
    REQUIRE(mesh.MergeVertices(0, 2, 1.0, {}, merge) == MeshEditStatus::Ok);
    CHECK(IsSound(mesh) && merge.kind == MeshVertexMergeKind::EdgeCollapsed);
    CHECK(mesh.TriangleCount() == 3 && mesh.Position(0) == Vec3d(0, 1, 0));
}

TEST(DynamicMeshMerge_InnerVerticesNeedAnOption) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 2, 2);
    SystemAllocator other;
    DynamicMesh solid(other);
    BuildTetrahedron(solid);
    MeshAppendOffsets offsets;
    REQUIRE(mesh.Append(solid, offsets));
    const uint64 version = mesh.ShapeVersion();
    MeshVertexMerge merge;
    CHECK(mesh.MergeVertices(4, offsets.vertex, 0.0, {}, merge) == MeshEditStatus::CreatesBowtie);
    CHECK(mesh.MergeVertices(0, offsets.vertex, 0.0, {}, merge) == MeshEditStatus::CreatesBowtie);
    CHECK(mesh.ShapeVersion() == version && merge.keptVertex == InvalidMeshId);
    // 삼각형이 없는 정점은 옵션 없이 합친다.
    const uint32 lone = AddPoint(mesh, 5, 5, 5);
    REQUIRE(mesh.MergeVertices(4, lone, 1.0, {}, merge) == MeshEditStatus::Ok);
    CHECK(mesh.Position(4) == Vec3d(5, 5, 5) && !mesh.IsVertex(lone) && !mesh.IsBowtieVertex(4));

    MeshVertexMergeOptions options;
    options.allowInteriorBowties = true;
    REQUIRE(mesh.MergeVertices(4, offsets.vertex, 0.0, options, merge) == MeshEditStatus::Ok);
    CHECK(IsSound(mesh) && mesh.IsBowtieVertex(4) && mesh.VertexTriangleCount(4) == 9);
}

TEST(DynamicMeshMerge_SplitsAVertex) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 2, 2);
    // 가운데 정점 4의 위쪽(y가 1보다 큰) 삼각형을 뗀다.
    Array<uint32> upper(allocator);
    for (const uint32 triangle : mesh.VertexTriangles(4)) {
        if (mesh.TriangleCentroid(triangle).y > 1.0) {
            REQUIRE(upper.TryPushBack(triangle));
        }
    }

    REQUIRE(upper.Size() == 3);
    // 두 번 준 삼각형은 한 번으로 본다.
    REQUIRE(upper.TryPushBack(upper[0]));
    const uint32 edges = mesh.EdgeCount();
    MeshVertexSplit split;
    REQUIRE(mesh.SplitVertex(4, upper.View(), split) == MeshEditStatus::Ok);
    CHECK(IsSound(mesh) && split.vertex == 4 && split.newVertex == 9);
    CHECK(mesh.Position(9) == mesh.Position(4));
    // 갈라진 두 모서리만 새로 생긴다.
    CHECK(mesh.EdgeCount() == edges + 2);
    CHECK(mesh.VertexTriangleCount(9) == 3 && mesh.VertexTriangleCount(4) == 3);
    CHECK(mesh.IsBoundaryVertex(4) && mesh.IsBoundaryVertex(9));
    for (const uint32 triangle : mesh.VertexTriangles(9)) {
        CHECK(upper.Contains(triangle));
    }

    // 도로 붙인다.
    MeshVertexMerge merge;
    REQUIRE(mesh.MergeVertices(4, 9, 0.0, {}, merge) == MeshEditStatus::Ok);
    CHECK(IsSound(mesh) && merge.kind == MeshVertexMergeKind::EdgesMerged);
    CHECK(mesh.EdgeCount() == edges && !mesh.IsBoundaryVertex(4));
}

TEST(DynamicMeshMerge_SplitMovesEverythingOrNothing) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildFan(mesh, 4, true);
    Array<uint32> all(allocator);
    for (const uint32 triangle : mesh.VertexTriangles(0)) {
        REQUIRE(all.TryPushBack(triangle));
    }

    const uint64 version = mesh.ShapeVersion();
    MeshVertexSplit split;
    const uint32 missing[1] = {77};
    CHECK(mesh.SplitVertex(77, all.View(), split) == MeshEditStatus::NotAVertex);
    CHECK(mesh.SplitVertex(0, Span<const uint32>(), split) == MeshEditStatus::InvalidValue);
    CHECK(mesh.SplitVertex(0, Span<const uint32>(missing, 1), split) ==
          MeshEditStatus::NotATriangle);
    // 정점 1은 삼각형 둘에만 있다.
    CHECK(mesh.SplitVertex(1, all.View(), split) == MeshEditStatus::InvalidValue);
    CHECK(mesh.ShapeVersion() == version && split.newVertex == InvalidMeshId);

    REQUIRE(mesh.SplitVertex(0, all.View(), split) == MeshEditStatus::Ok);
    CHECK(IsSound(mesh) && mesh.VertexTriangleCount(0) == 0 && mesh.VertexEdgeCount(0) == 0);
    CHECK(mesh.VertexTriangleCount(split.newVertex) == 4 && mesh.EdgeCount() == 8);
}

TEST(DynamicMeshMerge_OutOfMemoryChangesNothing) {
    CheckFailures(
        2, [](DynamicMesh& mesh) noexcept { BuildGrid(mesh, 2, 2); },
        [](DynamicMesh& mesh) noexcept {
            const uint32 triangles[1] = {mesh.EdgeTriangles(mesh.FindEdge(4, 1))[0]};
            MeshVertexSplit split;
            return ToErrorCode(mesh.SplitVertex(4, Span<const uint32>(triangles, 1), split));
        });
    // 합치기는 할당하지 않는다.
    CheckFailures(0, BuildCrack, [](DynamicMesh& mesh) noexcept {
        MeshEdgeMerge edges;
        MeshVertexMerge vertices;
        CHECK(mesh.MergeVertices(1, 4, 0.0, {}, vertices) == MeshEditStatus::Ok);
        const MeshEditStatus status =
            mesh.MergeEdges(mesh.FindEdge(1, 3), mesh.FindEdge(1, 6), 0.0, Checked, edges);
        CHECK(status == MeshEditStatus::Ok);
        return ToErrorCode(status);
    });
}

} // namespace dynamic_mesh_merge_tests_file
