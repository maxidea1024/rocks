// 정점과 삼각형을 더하고 지우는 시험이다(Docs/Design/DynamicMesh 5.3·5.8절).
#include "DynamicMeshFailures.h"
#include "DynamicMeshTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Text/StringView.h>
#include <TestSupport/Test.h>

using namespace rocks;

namespace dynamic_mesh_edit_tests_file {

using namespace rocks::dynamic_mesh_test;

double NotANumber() noexcept {
    return platform::PlatformMath::QuietNaN<double>();
}

TEST(DynamicMesh_SharesEdgesBetweenTriangles) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    CHECK(mesh.IsCompact() && !mesh.IsClosed() && mesh.Bounds().IsEmpty());
    BuildGrid(mesh, 1, 1);
    REQUIRE(IsSound(mesh));
    CHECK(mesh.VertexCount() == 4 && mesh.TriangleCount() == 2 && mesh.EdgeCount() == 5);

    const uint32 diagonal = mesh.FindEdge(2, 1);
    REQUIRE(diagonal != InvalidMeshId);
    CHECK((mesh.EdgeVertices(diagonal) == MeshIndexPair{{1, 2}}));
    CHECK((mesh.EdgeTriangles(diagonal) == MeshIndexPair{{0, 1}}));
    CHECK(!mesh.IsBoundaryEdge(diagonal));
    CHECK(mesh.OpposingVertex(diagonal, 0) == 0 && mesh.OpposingVertex(diagonal, 1) == 3);
    CHECK(mesh.OtherVertex(diagonal, 1) == 2 && mesh.OtherVertex(diagonal, 3) == InvalidMeshId);
    CHECK(mesh.OtherTriangle(diagonal, 1) == 0);
    CHECK(mesh.NeighborTriangle(0, mesh.TriangleEdges(0).IndexOf(diagonal)) == 1);
    CHECK(mesh.FindEdge(0, 3) == InvalidMeshId && mesh.FindEdge(1, 1) == InvalidMeshId);
    CHECK(mesh.FindEdge(1, 99) == InvalidMeshId);
    CHECK(mesh.FindTriangle(3, 2, 1) == 1 && mesh.FindTriangle(0, 1, 3) == InvalidMeshId);
    CHECK(mesh.OpposingVertex(mesh.FindEdge(0, 1), 1) == InvalidMeshId);

    CHECK(mesh.TriangleNormal(0) == Vec3d(0, 0, 1) && mesh.TriangleArea(1) == 0.5);
    CHECK(mesh.Bounds().min == Vec3d(0, 0, 0) && mesh.Bounds().max == Vec3d(1, 1, 0));
    CHECK(mesh.IsBoundaryVertex(0) && mesh.IsBoundaryTriangle(0) && !mesh.IsClosed());
}

TEST(DynamicMesh_RingsVisitEachElementOnce) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 2, 2);
    REQUIRE(IsSound(mesh));
    // 가운데 정점에는 모서리와 삼각형이 여섯씩 붙는다.
    constexpr uint32 Center = 4;
    CHECK(mesh.VertexEdgeCount(Center) == 6 && mesh.VertexTriangleCount(Center) == 6);
    uint32 edges = 0;
    uint32 triangles = 0;
    uint32 neighborBits = 0;
    uint32 triangleBits = 0;
    for (const uint32 edge : mesh.VertexEdges(Center)) {
        CHECK(mesh.EdgeVertices(edge).Contains(Center));
        ++edges;
    }

    for (const uint32 neighbor : mesh.VertexNeighbors(Center)) {
        neighborBits |= 1u << neighbor;
    }

    for (const uint32 triangle : mesh.VertexTriangles(Center)) {
        CHECK(mesh.TriangleVertices(triangle).Contains(Center));
        triangleBits |= 1u << triangle;
        ++triangles;
    }

    CHECK(edges == 6 && triangles == 6);
    CHECK(neighborBits == ((1u << 1) | (1u << 2) | (1u << 3) | (1u << 5) | (1u << 6) | (1u << 7)));
    CHECK(triangleBits == ((1u << 1) | (1u << 2) | (1u << 3) | (1u << 4) | (1u << 5) | (1u << 6)));

    const uint32 lonely = AddPoint(mesh, 9, 9, 9);
    for (const uint32 edge : mesh.VertexEdges(lonely)) {
        CHECK(edge == InvalidMeshId);
    }
    for (const uint32 triangle : mesh.VertexTriangles(lonely)) {
        CHECK(triangle == InvalidMeshId);
    }
    CHECK(!mesh.IsBoundaryVertex(lonely) && !mesh.IsBowtieVertex(lonely));
}

TEST(DynamicMesh_RefusedEditsChangeNothing) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 1, 1);
    const uint32 extra = AddPoint(mesh, 5, 5, 5);
    DynamicMesh before(allocator);
    REQUIRE(before.CopyFrom(mesh));
    const uint64 shape = mesh.ShapeVersion();
    const uint64 topology = mesh.TopologyVersion();

    uint32 triangle = 77;
    CHECK(mesh.AddTriangle({{0, 1, 99}}, triangle) == MeshEditStatus::NotAVertex);
    CHECK(mesh.AddTriangle({{0, 1, 1}}, triangle) == MeshEditStatus::RepeatedVertex);
    CHECK(mesh.AddTriangle({{1, 2, extra}}, triangle) == MeshEditStatus::NonmanifoldEdge);
    CHECK(triangle == 77);
    CHECK(mesh.InsertVertex(0, Vec3d()) == MeshEditStatus::AlreadyExists);
    CHECK(mesh.InsertVertex(InvalidMeshId, Vec3d()) == MeshEditStatus::InvalidValue);
    CHECK(mesh.InsertVertex(9, Vec3d(0, NotANumber(), 0)) == MeshEditStatus::InvalidValue);
    CHECK(mesh.InsertTriangle(1, {{0, 1, extra}}) == MeshEditStatus::AlreadyExists);
    CHECK(mesh.InsertTriangle(InvalidMeshId, {{0, 1, extra}}) == MeshEditStatus::InvalidValue);
    CHECK(mesh.InsertTriangle(9, {{0, 0, extra}}) == MeshEditStatus::RepeatedVertex);
    CHECK(mesh.RemoveTriangle(9) == MeshEditStatus::NotATriangle);
    CHECK(mesh.RemoveVertex(9) == MeshEditStatus::NotAVertex);
    CHECK(mesh.SetTriangle(9, {{0, 1, 2}}) == MeshEditStatus::NotATriangle);
    CHECK(mesh.SetTriangle(0, {{0, 1, 9}}) == MeshEditStatus::NotAVertex);
    CHECK(mesh.ReverseTriangle(9) == MeshEditStatus::NotATriangle);
    CHECK(mesh.SetPosition(9, Vec3d()) == MeshEditStatus::NotAVertex);
    CHECK(mesh.SetPosition(0, Vec3d(NotANumber(), 0, 0)) == MeshEditStatus::InvalidValue);
    const auto added = mesh.AddVertex(Vec3d(NotANumber(), 0, 0));
    CHECK(!added && added.Error() == ErrorCode::InvalidArgument);

    CHECK(mesh.ShapeVersion() == shape && mesh.TopologyVersion() == topology);
    CHECK(IsSound(mesh) && IsSameMesh(mesh, before));
}

TEST(DynamicMesh_RemovesTriangles) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 1, 1);
    REQUIRE(mesh.RemoveTriangle(0) == MeshEditStatus::Ok);
    CHECK(IsSound(mesh));
    // 정점 0만 홀로 남아 함께 없어진다. 대각선은 경계가 된다.
    CHECK(!mesh.IsVertex(0) && mesh.VertexCount() == 3 && mesh.EdgeCount() == 3);
    CHECK(mesh.IsBoundaryEdge(mesh.FindEdge(1, 2)));
    CHECK((mesh.EdgeTriangles(mesh.FindEdge(1, 2)) == MeshIndexPair{{1, InvalidMeshId}}));
    CHECK(!mesh.IsCompact());

    REQUIRE(mesh.RemoveTriangle(1, IsolatedVertices::Keep) == MeshEditStatus::Ok);
    CHECK(IsSound(mesh) && mesh.VertexCount() == 3 && mesh.EdgeCount() == 0);
    CHECK(mesh.RemoveIsolatedVertices() == 3 && mesh.VertexCount() == 0);
    CHECK(mesh.RemoveIsolatedVertices() == 0);
    CHECK(IsSound(mesh));
}

TEST(DynamicMesh_RemovesAVertexWithItsTriangles) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 2, 2);
    REQUIRE(mesh.RemoveVertex(4) == MeshEditStatus::Ok);
    CHECK(IsSound(mesh));
    CHECK(!mesh.IsVertex(4) && mesh.VertexCount() == 8 && mesh.TriangleCount() == 2);
    // 이웃 정점은 삼각형이 없어도 남는다.
    CHECK(mesh.IsVertex(1) && mesh.VertexTriangleCount(1) == 1);
    CHECK(mesh.IsVertex(2) && mesh.VertexTriangleCount(2) == 0);
}

TEST(DynamicMesh_ReusesAndInsertsIds) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 1, 1);
    REQUIRE(mesh.RemoveTriangle(0) == MeshEditStatus::Ok);
    CHECK(AddPoint(mesh, 0, 0, 0) == 0);
    CHECK(AddFace(mesh, 0, 2, 1) == 0);
    CHECK(IsSound(mesh) && mesh.IsCompact() && mesh.EdgeCount() == 5);

    REQUIRE(mesh.InsertVertex(7, Vec3d(7, 0, 0)) == MeshEditStatus::Ok);
    REQUIRE(mesh.InsertTriangle(5, {{0, 1, 7}}) == MeshEditStatus::Ok);
    CHECK(IsSound(mesh) && mesh.VertexIdLimit() == 8 && mesh.VertexCount() == 5);
    CHECK(mesh.TriangleIdLimit() == 6 && mesh.TriangleCount() == 3);
    CHECK(!mesh.IsVertex(5) && !mesh.IsTriangle(4));
    REQUIRE(mesh.InsertVertex(5, Vec3d(5, 0, 0)) == MeshEditStatus::Ok);
    CHECK(mesh.Position(5) == Vec3d(5, 0, 0));
    uint32 last = 0;
    uint32 count = 0;
    for (const uint32 vertex : mesh.Vertices()) {
        CHECK(count == 0 || vertex > last);
        last = vertex;
        ++count;
    }
    CHECK(last == 7 && count == 6);
}

TEST(DynamicMesh_SetTriangleKeepsTheId) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 1, 1);
    // 대각선에는 이미 삼각형이 둘이지만 하나가 이 삼각형 자신이다.
    const uint32 extra = AddPoint(mesh, -1, -1, 0);
    REQUIRE(mesh.SetTriangle(0, {{extra, 2, 1}}) == MeshEditStatus::Ok);
    CHECK(IsSound(mesh) && !mesh.IsVertex(0));
    CHECK((mesh.TriangleVertices(0) == MeshIndexTriple{{extra, 2, 1}}));
    CHECK((mesh.EdgeTriangles(mesh.FindEdge(1, 2)).Contains(0)));

    // 같은 값을 다시 넣어도 정점이 없어지지 않는다.
    REQUIRE(mesh.SetTriangle(0, {{extra, 2, 1}}) == MeshEditStatus::Ok);
    CHECK(IsSound(mesh) && mesh.VertexCount() == 4 && mesh.TriangleCount() == 2);

    const uint32 far = AddPoint(mesh, 5, 0, 0);
    REQUIRE(mesh.SetTriangle(0, {{1, 3, far}}, IsolatedVertices::Keep) == MeshEditStatus::Ok);
    CHECK(IsSound(mesh) && mesh.IsVertex(extra) && mesh.VertexTriangleCount(extra) == 0);
}

TEST(DynamicMesh_Reverses) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildTetrahedron(mesh);
    REQUIRE(IsSound(mesh) && mesh.IsClosed());
    CHECK(mesh.TriangleNormal(0) == Vec3d(0, 0, -1));
    const uint32 edges = mesh.EdgeCount();
    mesh.ReverseOrientation();
    CHECK(IsSound(mesh) && mesh.EdgeCount() == edges);
    CHECK(mesh.TriangleNormal(0) == Vec3d(0, 0, 1));
    REQUIRE(mesh.ReverseTriangle(0) == MeshEditStatus::Ok);
    CHECK(IsSound(mesh) && mesh.TriangleNormal(0) == Vec3d(0, 0, -1));
}

TEST(DynamicMesh_VersionsFollowEdits) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 1, 1);
    const uint64 shape = mesh.ShapeVersion();
    const uint64 topology = mesh.TopologyVersion();
    REQUIRE(mesh.SetPosition(0, Vec3d(0, 0, 3)) == MeshEditStatus::Ok);
    CHECK(mesh.ShapeVersion() == shape + 1 && mesh.TopologyVersion() == topology);
    CHECK(mesh.Position(0) == Vec3d(0, 0, 3));
    REQUIRE(mesh.RemoveTriangle(0) == MeshEditStatus::Ok);
    CHECK(mesh.ShapeVersion() == shape + 2 && mesh.TopologyVersion() == topology + 1);
    mesh.Clear();
    CHECK(mesh.TopologyVersion() == topology + 2 && mesh.VertexIdLimit() == 0);
    mesh.Clear();
    CHECK(mesh.TopologyVersion() == topology + 2);
    CHECK(IsSound(mesh));
}

TEST(DynamicMesh_StatusNamesAndCodes) {
    CHECK(StringView(MeshEditStatusName(MeshEditStatus::Ok)) == "Ok");
    CHECK(ToErrorCode(MeshEditStatus::Ok) == ErrorCode::None);
    for (uint32 value = 1; value <= static_cast<uint32>(MeshEditStatus::AttributeSeam); ++value) {
        const auto status = static_cast<MeshEditStatus>(value);
        CHECK(StringView(MeshEditStatusName(status)) != "Unknown");
        CHECK(ToErrorCode(status) != ErrorCode::None);
    }

    CHECK(ToErrorCode(MeshEditStatus::OutOfMemory) == ErrorCode::OutOfMemory);
    CHECK(ToErrorCode(MeshEditStatus::NonmanifoldEdge) == ErrorCode::Unsupported);
}

// 삼각형 둘과 홀로 있는 정점 4다.
void BuildFailureMesh(DynamicMesh& mesh) noexcept {
    BuildGrid(mesh, 1, 1);
    (void)AddPoint(mesh, 0, -1, 0);
}

TEST(DynamicMesh_OutOfMemoryChangesNothing) {
    CheckFailures(1, BuildFailureMesh, [](DynamicMesh& mesh) noexcept {
        const auto added = mesh.AddVertex(Vec3d(1, 2, 3));
        return added ? ErrorCode::None : added.Error();
    });
    CheckFailures(2, BuildFailureMesh, [](DynamicMesh& mesh) noexcept {
        return ToErrorCode(mesh.InsertVertex(200, Vec3d(1, 2, 3)));
    });
    // 모서리와 삼각형의 저장소가 따로 실패한다.
    CheckFailures(2, BuildFailureMesh, [](DynamicMesh& mesh) noexcept {
        uint32 added = InvalidMeshId;
        const MeshEditStatus status = mesh.AddTriangle({{0, 1, 4}}, added);
        CHECK((added != InvalidMeshId) == (status == MeshEditStatus::Ok));
        return ToErrorCode(status);
    });
    CheckFailures(2, BuildFailureMesh, [](DynamicMesh& mesh) noexcept {
        return ToErrorCode(mesh.InsertTriangle(200, {{0, 1, 4}}));
    });
    CheckFailures(1, BuildFailureMesh, [](DynamicMesh& mesh) noexcept {
        return ToErrorCode(mesh.SetTriangle(0, {{0, 1, 4}}));
    });
    CheckFailures(3, BuildFailureMesh, [](DynamicMesh& mesh) noexcept {
        MeshAppendOffsets offsets;
        const auto appended = mesh.Append(mesh, offsets);
        return appended ? ErrorCode::None : appended.Error();
    });
    // 빈 번호가 있어야 당길 것이 있다.
    CheckFailures(
        3,
        [](DynamicMesh& mesh) noexcept {
            BuildFailureMesh(mesh);
            REQUIRE(mesh.RemoveTriangle(0, IsolatedVertices::Keep) == MeshEditStatus::Ok);
        },
        [](DynamicMesh& mesh) noexcept {
            MeshCompactMap map(mesh.GetAllocator());
            const auto compacted = mesh.Compact(&map);
            return compacted ? ErrorCode::None : compacted.Error();
        });
    CheckFailures(3, BuildFailureMesh, [](DynamicMesh& mesh) noexcept {
        SystemAllocator system;
        DynamicMesh other(system);
        BuildOctahedron(other);
        const auto copied = mesh.CopyFrom(other);
        return copied ? ErrorCode::None : copied.Error();
    });
}

TEST(DynamicMesh_ReserveKeepsLaterAddsFromAllocating) {
    SystemAllocator system;
    for (uint32 attempt = 1; attempt <= 3; ++attempt) {
        test::NFailAllocator allocator(system);
        DynamicMesh mesh(allocator);
        allocator.FailOnAttempt(attempt);
        const auto reserved = mesh.Reserve(6, 8);
        allocator.DisableFailure();
        CHECK(!reserved && reserved.Error() == ErrorCode::OutOfMemory);
        CHECK(IsSound(mesh) && mesh.VertexIdLimit() == 0);
    }

    test::NFailAllocator allocator(system);
    DynamicMesh mesh(allocator);
    REQUIRE(mesh.Reserve(6, 8));
    allocator.FailOnAttempt(1);
    BuildOctahedron(mesh);
    allocator.DisableFailure();
    CHECK(mesh.VertexCount() == 6 && mesh.EdgeCount() == 12 && mesh.TriangleCount() == 8);
    CHECK(IsSound(mesh));
}

TEST(DynamicMesh_AddsACopyOfItsOwnVertex) {
    SystemAllocator allocator;
    for (const bool insert : {false, true}) {
        DynamicMesh mesh(allocator);
        BuildGrid(mesh, 1, 1);
        // 다음 더하기에서 저장소가 옮겨진다.
        MakeTight(mesh);
        const Vec3d expected = mesh.Position(3);
        if (insert) {
            CHECK(mesh.InsertVertex(4, mesh.Position(3)) == MeshEditStatus::Ok);
        } else {
            CHECK(mesh.AddVertex(mesh.Position(3)));
        }

        CHECK(mesh.VertexCount() == 5 && mesh.Position(4) == expected);
    }
}

TEST(DynamicMesh_SetTriangleKeepsTheEdgesItStillUses) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    for (uint32 point = 0; point < 4; ++point) {
        (void)AddPoint(mesh, point, point * point, 0);
    }

    const uint32 triangle = AddFace(mesh, 0, 1, 2);
    const MeshIndexTriple edges = mesh.TriangleEdges(triangle);
    REQUIRE(mesh.SetTriangle(triangle, {{0, 1, 2}}) == MeshEditStatus::Ok);
    CHECK(mesh.TriangleEdges(triangle) == edges && IsSound(mesh));
    // 돌린 차례와 뒤집은 차례에서도 같은 두 정점은 같은 모서리다.
    REQUIRE(mesh.SetTriangle(triangle, {{2, 1, 0}}) == MeshEditStatus::Ok);
    CHECK((mesh.TriangleEdges(triangle) == MeshIndexTriple{{edges[1], edges[0], edges[2]}}));
    REQUIRE(mesh.SetTriangle(triangle, {{0, 1, 3}}) == MeshEditStatus::Ok);
    CHECK(mesh.TriangleEdges(triangle)[0] == edges[0] && !mesh.IsVertex(2));
    CHECK(mesh.EdgeCount() == 3 && IsSound(mesh));
}

} // namespace dynamic_mesh_edit_tests_file
