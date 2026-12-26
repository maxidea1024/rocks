// 메시를 통째로 옮기고 번호를 당기는 시험이다(Docs/Design/DynamicMesh 5.3·5.8절).
#include "DynamicMeshTestSupport.h"

#include <Core/Move.h>
#include <TestSupport/Test.h>

using namespace rocks;

namespace dynamic_mesh_copy_tests_file {

using namespace rocks::dynamic_mesh_test;

TEST(DynamicMeshCopy_KeepsIds) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 3, 2);
    REQUIRE(mesh.RemoveVertex(5) == MeshEditStatus::Ok);
    REQUIRE(mesh.RemoveTriangle(0) == MeshEditStatus::Ok);
    DynamicMesh copy(allocator);
    BuildTetrahedron(copy);
    const uint64 version = copy.TopologyVersion();
    REQUIRE(copy.CopyFrom(mesh));
    CHECK(IsSound(copy) && IsSameMesh(copy, mesh));
    CHECK(copy.TopologyVersion() > version);

    // 원본과 따로다.
    REQUIRE(mesh.SetPosition(6, Vec3d(9, 9, 9)) == MeshEditStatus::Ok);
    CHECK(copy.Position(6) != Vec3d(9, 9, 9));
    REQUIRE(copy.CopyFrom(copy));
    CHECK(IsSound(copy));

    DynamicMesh moved(Move(copy));
    CHECK(IsSound(moved) && moved.TriangleCount() == mesh.TriangleCount());
    CHECK(copy.VertexIdLimit() == 0 && copy.EdgeIdLimit() == 0 && IsSound(copy));
    REQUIRE(moved.CopyFrom(DynamicMesh(allocator)));
    CHECK(IsSound(moved) && moved.VertexCount() == 0);
}

TEST(DynamicMeshCopy_MovesNeverRepeatAVersion) {
    SystemAllocator allocator;
    DynamicMesh target(allocator);
    BuildGrid(target, 1, 1);
    DynamicMesh source(allocator);
    BuildOctahedron(source);
    REQUIRE(source.RemoveVertex(0) == MeshEditStatus::Ok);
    const uint64 targetShape = target.ShapeVersion();
    const uint64 targetTopology = target.TopologyVersion();
    const uint64 sourceShape = source.ShapeVersion();
    const uint64 sourceTopology = source.TopologyVersion();
    target = Move(source);
    CHECK(target.TriangleCount() == 4 && IsSound(target));
    CHECK(target.ShapeVersion() > targetShape && target.TopologyVersion() > targetTopology);
    CHECK(source.VertexCount() == 0 && IsSound(source));
    CHECK(source.ShapeVersion() > sourceShape && source.TopologyVersion() > sourceTopology);

    // 새로 만드는 쪽은 이어서 세고, 내준 쪽은 는다.
    const uint64 before = target.TopologyVersion();
    const DynamicMesh built(Move(target));
    CHECK(built.TopologyVersion() == before && target.TopologyVersion() > before);
    // 내준 메시는 다시 쓸 수 있다.
    BuildGrid(source, 1, 1);
    CHECK(source.TriangleCount() == 2 && IsSound(source));
}

TEST(DynamicMeshCopy_AppendsWithOffsets) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 1, 1);
    DynamicMesh other(allocator);
    BuildOctahedron(other);
    REQUIRE(other.RemoveVertex(0) == MeshEditStatus::Ok);
    MeshAppendOffsets offsets;
    REQUIRE(mesh.Append(other, offsets));
    CHECK(IsSound(mesh));
    CHECK(offsets.vertex == 4 && offsets.edge == 5 && offsets.triangle == 2);
    CHECK(!mesh.IsVertex(4) && mesh.VertexCount() == 9 && mesh.TriangleCount() == 6);
    for (const uint32 triangle : other.Triangles()) {
        const MeshIndexTriple expected = other.TriangleVertices(triangle);
        const MeshIndexTriple actual = mesh.TriangleVertices(offsets.triangle + triangle);
        for (uint32 corner = 0; corner < 3; ++corner) {
            CHECK(actual[corner] == expected[corner] + offsets.vertex);
        }
    }

    // 자기 자신도 붙인다.
    const uint32 triangles = mesh.TriangleCount();
    REQUIRE(mesh.Append(mesh, offsets));
    CHECK(IsSound(mesh) && mesh.TriangleCount() == triangles * 2);
    // 붙인 뒤 빈 번호를 다시 쓴다.
    const uint32 limit = mesh.VertexIdLimit();
    CHECK(AddPoint(mesh, 1, 1, 1) < limit);
    CHECK(IsSound(mesh));

    const uint64 version = mesh.TopologyVersion();
    REQUIRE(mesh.Append(DynamicMesh(allocator), offsets));
    CHECK(mesh.TopologyVersion() == version && offsets.vertex == mesh.VertexIdLimit());
}

TEST(DynamicMeshCopy_CompactKeepsTheOrder) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 3, 3);
    REQUIRE(mesh.RemoveVertex(5) == MeshEditStatus::Ok);
    REQUIRE(mesh.RemoveVertex(0) == MeshEditStatus::Ok);
    DynamicMesh before(allocator);
    REQUIRE(before.CopyFrom(mesh));
    MeshCompactMap map(allocator);
    REQUIRE(mesh.Compact(&map));
    CHECK(IsSound(mesh) && mesh.IsCompact());
    CHECK(mesh.VertexCount() == before.VertexCount() && mesh.EdgeCount() == before.EdgeCount());
    CHECK(map.vertices[0] == InvalidMeshId && map.vertices[1] == 0 && map.vertices[6] == 4);
    for (const uint32 vertex : before.Vertices()) {
        CHECK(mesh.Position(map.vertices[vertex]) == before.Position(vertex));
    }
    for (const uint32 triangle : before.Triangles()) {
        const MeshIndexTriple old = before.TriangleVertices(triangle);
        const MeshIndexTriple now = mesh.TriangleVertices(map.triangles[triangle]);
        for (uint32 corner = 0; corner < 3; ++corner) {
            CHECK(now[corner] == map.vertices[old[corner]]);
        }
    }
    for (const uint32 edge : before.Edges()) {
        CHECK(mesh.EdgeVertices(map.edges[edge])[0] == map.vertices[before.EdgeVertices(edge)[0]]);
    }

    // 빈 번호가 없으면 표만 채운다.
    const uint64 version = mesh.TopologyVersion();
    REQUIRE(mesh.Compact(&map));
    CHECK(mesh.TopologyVersion() == version && map.vertices[3] == 3);
    REQUIRE(mesh.Compact());
    CHECK(mesh.TopologyVersion() == version);
}

} // namespace dynamic_mesh_copy_tests_file
