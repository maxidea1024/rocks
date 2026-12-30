// 정점 둘레의 이어진 묶음 시험이다(Docs/Design/DynamicMesh 5.3절).
#include "DynamicMeshTestSupport.h"

#include <TestSupport/Test.h>

using namespace rocks;

namespace dynamic_mesh_fan_tests_file {

using namespace rocks::dynamic_mesh_test;

struct Fans {
    explicit Fans(Allocator& allocator) noexcept : triangles(allocator), fans(allocator) {
    }

    Array<uint32> triangles;
    Array<MeshFan> fans;
};

// 묶음마다 이웃한 두 삼각형이 vertex에 닿는 모서리를 나눠 쓰고, 삼각형이 모두 한 번씩 나오는지다.
bool AreFansSound(const DynamicMesh& mesh, uint32 vertex, const Fans& result) noexcept {
    if (result.triangles.Size() != mesh.VertexTriangleCount(vertex)) {
        return false;
    }

    uint32 next = 0;
    for (const MeshFan& fan : result.fans) {
        if (fan.first != next || fan.count == 0) {
            return false;
        }

        next += fan.count;
        const uint32 steps = fan.closed ? fan.count : fan.count - 1;
        for (uint32 step = 0; step < steps; ++step) {
            const uint32 current = result.triangles[fan.first + step];
            const uint32 following = result.triangles[fan.first + (step + 1) % fan.count];
            bool shared = false;
            for (const uint32 edge : mesh.TriangleEdges(current).ids) {
                shared = shared || (mesh.EdgeVertices(edge).Contains(vertex) &&
                                    mesh.EdgeTriangles(edge).Contains(following));
            }

            if (!shared) {
                return false;
            }
        }
    }

    for (const uint32 triangle : mesh.VertexTriangles(vertex)) {
        if (!result.triangles.Contains(triangle)) {
            return false;
        }
    }

    return next == result.triangles.Size();
}

TEST(DynamicMeshFan_WalksOpenAndClosedFans) {
    SystemAllocator allocator;
    Fans result(allocator);
    DynamicMesh open(allocator);
    BuildFan(open, 5, false);
    REQUIRE(IsSound(open) && open.VertexFans(0, result.triangles, result.fans));
    CHECK(AreFansSound(open, 0, result));
    REQUIRE(result.fans.Size() == 1);
    CHECK(!result.fans[0].closed && !open.IsBowtieVertex(0));

    DynamicMesh closed(allocator);
    BuildFan(closed, 6, true);
    REQUIRE(IsSound(closed) && closed.VertexFans(0, result.triangles, result.fans));
    CHECK(AreFansSound(closed, 0, result));
    REQUIRE(result.fans.Size() == 1);
    CHECK(result.fans[0].closed && !closed.IsBowtieVertex(0));

    const uint32 lonely = AddPoint(closed, 9, 9, 9);
    REQUIRE(closed.VertexFans(lonely, result.triangles, result.fans));
    CHECK(result.triangles.IsEmpty() && result.fans.IsEmpty());
}

TEST(DynamicMeshFan_SeparatesBowties) {
    SystemAllocator allocator;
    Fans result(allocator);
    // 두 열린 부채꼴과 닫힌 묶음 둘이 정점 0을 나눠 쓴다.
    DynamicMesh mesh(allocator);
    BuildFan(mesh, 2, false);
    const uint32 a = AddPoint(mesh, 0, 0, 5);
    const uint32 b = AddPoint(mesh, 1, 0, 5);
    (void)AddFace(mesh, 0, a, b);
    CHECK(IsSound(mesh) && mesh.IsBowtieVertex(0));
    REQUIRE(mesh.VertexFans(0, result.triangles, result.fans));
    CHECK(AreFansSound(mesh, 0, result) && result.fans.Size() == 2);

    for (uint32 loop = 0; loop < 2; ++loop) {
        uint32 rim[3];
        for (uint32 index = 0; index < 3; ++index) {
            rim[index] = AddPoint(mesh, index, loop, 10);
        }
        for (uint32 index = 0; index < 3; ++index) {
            (void)AddFace(mesh, 0, rim[index], rim[(index + 1) % 3]);
        }
    }

    CHECK(IsSound(mesh) && mesh.IsBowtieVertex(0));
    REQUIRE(mesh.VertexFans(0, result.triangles, result.fans));
    CHECK(AreFansSound(mesh, 0, result));
    REQUIRE(result.fans.Size() == 4);
    CHECK(!result.fans[0].closed && !result.fans[1].closed);
    CHECK(result.fans[2].closed && result.fans[3].closed);
}

// 앞뒤로 포갠 두 삼각형은 어느 정점에서나 닫힌 묶음 하나다.
TEST(DynamicMeshFan_TwoSidedTriangleIsClosed) {
    SystemAllocator allocator;
    Fans result(allocator);
    DynamicMesh mesh(allocator);
    BuildFan(mesh, 1, false);
    (void)AddFace(mesh, 0, 1, 2);
    CHECK(IsSound(mesh) && mesh.IsClosed() && mesh.EdgeCount() == 3);
    REQUIRE(mesh.VertexFans(1, result.triangles, result.fans));
    CHECK(AreFansSound(mesh, 1, result));
    REQUIRE(result.fans.Size() == 1);
    CHECK(result.fans[0].closed && result.fans[0].count == 2);
}

} // namespace dynamic_mesh_fan_tests_file
