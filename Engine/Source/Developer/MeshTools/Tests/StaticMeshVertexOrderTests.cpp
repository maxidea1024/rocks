// 정적 메시 LOD의 삼각형·정점 순서 시험이다(Docs/Design/MeshAnimationAssets 5.7.3절): 섹션마다 같은
// 삼각형 집합, 처음 쓰이는 순서, 쓰이지 않는 정점 빼기, 채널마다 옮기기, 오류.
#include <Core/Memory/SystemAllocator.h>
#include <MeshTools/StaticMeshVertexOrder.h>
#include <TestSupport/Test.h>

using namespace rocks;

namespace static_mesh_vertex_order_tests_file {

namespace {

constexpr uint32 Side = 9;
constexpr uint32 VertexTotal = Side * Side + 1;

// 정점 v의 모든 값이 v에서 정해지는 격자다. 삼각형을 뒤섞고 섹션 둘로 나눈다. 정점 0은 쓰지 않는다.
bool MakeMesh(StaticMeshBuildResult& out) noexcept {
    out.texCoordChannels = 2;
    for (uint32 vertex = 0; vertex < VertexTotal; ++vertex) {
        const auto value = static_cast<float>(vertex);
        if (!out.positions.TryPushBack(Vec3(value, 0.0f, 0.0f)) ||
            !out.normals.TryPushBack(Vec3(0.0f, value, 0.0f)) ||
            !out.tangents.TryPushBack(Vec3(0.0f, 0.0f, value)) ||
            !out.binormalSigns.TryPushBack(vertex % 2 == 0 ? 1.0f : -1.0f) ||
            !out.colors.TryPushBack(Vec4(value, value, value, value))) {
            return false;
        }
    }

    for (uint32 channel = 0; channel < 2; ++channel) {
        for (uint32 vertex = 0; vertex < VertexTotal; ++vertex) {
            if (!out.texCoords.TryPushBack(
                    Vec2(static_cast<float>(vertex), static_cast<float>(channel)))) {
                return false;
            }
        }
    }

    constexpr uint32 Cells = (Side - 1) * (Side - 1);
    for (uint32 step = 0; step < Cells; ++step) {
        // 서로소 걸음으로 칸 차례를 뒤섞는다.
        const uint32 cell = step * 37 % Cells;
        const uint32 corner = 1 + cell / (Side - 1) * Side + cell % (Side - 1);
        const uint32 quad[6] = {corner,     corner + 1,        corner + Side,
                                corner + 1, corner + Side + 1, corner + Side};
        for (const uint32 index : quad) {
            if (!out.indices.TryPushBack(index)) {
                return false;
            }
        }
    }

    MeshBuildSection first;
    first.triangleCount = Cells;
    MeshBuildSection second;
    second.firstIndex = Cells * 3;
    second.triangleCount = Cells;
    second.materialIndex = 1;
    return out.sections.TryPushBack(first).IsOk() &&
           out.sections.TryPushBack(MeshBuildSection{}).IsOk() &&
           out.sections.TryPushBack(second).IsOk();
}

// 섹션 삼각형의 순서와 무관한 합이다(감는 방향까지 — 가장 작은 번호부터 돌린 세 번호를 섞는다).
uint64 TriangleSum(const StaticMeshBuildResult& mesh, const MeshBuildSection& section) noexcept {
    uint64 sum = 0;
    for (uint32 triangle = 0; triangle < section.triangleCount; ++triangle) {
        uint64 corners[3] = {};
        uint32 lowest = 0;
        for (uint32 corner = 0; corner < 3; ++corner) {
            const uint32 vertex = mesh.indices[section.firstIndex + triangle * 3 + corner];
            corners[corner] = static_cast<uint64>(mesh.positions[vertex].x);
            lowest = corners[corner] < corners[lowest] ? corner : lowest;
        }

        const uint64 packed = corners[lowest] * 1000003 + corners[(lowest + 1) % 3] * 1009 +
                              corners[(lowest + 2) % 3];
        sum += packed * packed;
    }

    return sum;
}

// 최근 16개 정점만 남는 cache에서 다시 변환하는 정점 수다.
uint32 CacheMisses(const StaticMeshBuildResult& mesh) noexcept {
    constexpr uint32 CacheSize = 16;
    uint32 cache[CacheSize] = {};
    uint32 misses = 0;
    for (uint32& entry : cache) {
        entry = MeshNoIndex;
    }

    for (const uint32 index : mesh.indices) {
        bool found = false;
        for (const uint32 entry : cache) {
            found = found || entry == index;
        }

        if (!found) {
            cache[misses % CacheSize] = index;
            ++misses;
        }
    }

    return misses;
}

} // namespace

TEST(StaticMeshVertexOrder_KeepsTheMesh) {
    SystemAllocator allocator;
    StaticMeshBuildResult mesh(allocator);
    REQUIRE(MakeMesh(mesh));
    const uint64 first = TriangleSum(mesh, mesh.sections[0]);
    const uint64 second = TriangleSum(mesh, mesh.sections[2]);
    const uint32 misses = CacheMisses(mesh);
    REQUIRE(OptimizeStaticMeshOrder(mesh, allocator));
    CHECK(TriangleSum(mesh, mesh.sections[0]) == first);
    CHECK(TriangleSum(mesh, mesh.sections[2]) == second);
    CHECK(CacheMisses(mesh) < misses);

    // 쓰지 않는 정점 0이 빠지고 나머지는 처음 쓰이는 순서다.
    REQUIRE(mesh.VertexCount() == VertexTotal - 1);
    uint32 next = 0;
    for (const uint32 index : mesh.indices) {
        REQUIRE(index <= next);
        next += index == next ? 1 : 0;
    }

    CHECK(next == mesh.VertexCount());
    REQUIRE(mesh.texCoords.Size() == static_cast<usize>(mesh.VertexCount()) * 2);
    for (uint32 vertex = 0; vertex < mesh.VertexCount(); ++vertex) {
        const float value = mesh.positions[vertex].x;
        const Vec2& other = mesh.texCoords[mesh.VertexCount() + vertex];
        CHECK(mesh.normals[vertex].y == value && mesh.tangents[vertex].z == value &&
              mesh.colors[vertex].w == value && mesh.texCoords[vertex].x == value &&
              mesh.texCoords[vertex].y == 0.0f && other.x == value && other.y == 1.0f &&
              mesh.binormalSigns[vertex] == (static_cast<uint32>(value) % 2 == 0 ? 1.0f : -1.0f));
    }

    CHECK(mesh.sections[0].minVertex == 0 && mesh.sections[1].maxVertex == 0 &&
          mesh.sections[2].maxVertex == mesh.VertexCount() - 1);
}

TEST(StaticMeshVertexOrder_RejectsBadInput) {
    SystemAllocator allocator;
    StaticMeshBuildResult nothing(allocator);
    CHECK(OptimizeStaticMeshOrder(nothing, allocator));
    StaticMeshBuildResult mesh(allocator);
    REQUIRE(MakeMesh(mesh));
    mesh.sections[2].triangleCount += 1;
    CHECK(OptimizeStaticMeshOrder(mesh, allocator).Error() == ErrorCode::InvalidArgument);
    mesh.sections[2].triangleCount -= 1;
    REQUIRE(mesh.tangents.TryPopBack());
    CHECK(OptimizeStaticMeshOrder(mesh, allocator).Error() == ErrorCode::InvalidArgument);
}

} // namespace static_mesh_vertex_order_tests_file
