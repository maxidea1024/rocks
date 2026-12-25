#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <MeshReduction/MeshClusterBuild.h>
#include <MeshReduction/MeshVertexOrder.h>
#include <Platform/Memory.h>
#include <TestSupport/Test.h>

#include "MeshReductionTestMeshes.h"

// cluster 나누기·묶기와 순서 최적화의 시험이다(Docs/Design/Polyte 7.2절).
using namespace rocks;
using mesh_reduction_tests::AppendGrid;
using mesh_reduction_tests::AppendSphere;
using mesh_reduction_tests::FlatHeight;
using mesh_reduction_tests::TestMesh;

namespace mesh_cluster_build_tests_file {
namespace {

// 삼각형의 감는 방향까지 같은 표준 꼴이다(가장 작은 번호가 앞).
struct TriangleKey {
    uint32 a = 0;
    uint32 b = 0;
    uint32 c = 0;

    bool operator==(const TriangleKey& other) const noexcept = default;

    bool operator<(const TriangleKey& other) const noexcept {
        return a != other.a ? a < other.a : b != other.b ? b < other.b : c < other.c;
    }
};

bool SortedTriangles(Span<const uint32> indices, Array<TriangleKey>& out) noexcept {
    for (usize first = 0; first < indices.Size(); first += 3) {
        const uint32 a = indices[first];
        const uint32 b = indices[first + 1];
        const uint32 c = indices[first + 2];
        const TriangleKey key = a <= b && a <= c   ? TriangleKey{a, b, c}
                                : b <= a && b <= c ? TriangleKey{b, c, a}
                                                   : TriangleKey{c, a, b};
        if (!out.TryPushBack(key)) {
            return false;
        }
    }

    out.Sort(
        [](const TriangleKey& left, const TriangleKey& right) noexcept { return left < right; });
    return true;
}

bool SameTriangles(Span<const uint32> left, Span<const uint32> right) noexcept {
    SystemAllocator allocator;
    Array<TriangleKey> first(allocator);
    Array<TriangleKey> second(allocator);
    if (left.Size() != right.Size() || !SortedTriangles(left, first) ||
        !SortedTriangles(right, second)) {
        return false;
    }

    for (usize index = 0; index < first.Size(); ++index) {
        if (!(first[index] == second[index])) {
            return false;
        }
    }

    return true;
}

} // namespace

TEST(MeshClusterBuild_CoversEveryTriangleOnce) {
    SystemAllocator allocator;
    TestMesh mesh(allocator);
    REQUIRE(AppendSphere(48, 64, 100.0f, mesh));
    REQUIRE(AppendGrid(40, Vec3(300.0f, 0.0f, 0.0f), FlatHeight, mesh));
    const MeshClusterLimits cases[] = {MeshClusterLimits{}, MeshClusterLimits{64, 32, 124},
                                       MeshClusterLimits{256, 1, 1}};
    for (const MeshClusterLimits& limits : cases) {
        MeshClusterList list(allocator);
        REQUIRE(BuildMeshClusters(mesh.positions.View(), mesh.indices.View(), limits, list));
        CHECK(SameTriangles(mesh.indices.View(), list.indices.View()));
        uint32 next = 0;
        for (const MeshCluster& cluster : list.clusters) {
            CHECK(cluster.firstTriangle == next);
            CHECK(cluster.triangleCount >= 1);
            CHECK(cluster.triangleCount <= limits.maxTriangles);
            CHECK(cluster.vertexCount <= limits.maxVertices);
            next += cluster.triangleCount;
        }

        CHECK(next == mesh.TriangleCount());
        // 정점이 이어진 메시에서는 거의 가득 찬다.
        const auto count = static_cast<uint32>(list.clusters.Size());
        CHECK(count <= mesh.TriangleCount() / limits.minTriangles + 2);
    }
}

TEST(MeshClusterBuild_SameInputSameClusters) {
    SystemAllocator allocator;
    TestMesh mesh(allocator);
    REQUIRE(AppendSphere(40, 40, 10.0f, mesh));
    MeshClusterList first(allocator);
    MeshClusterList second(allocator);
    REQUIRE(BuildMeshClusters(mesh.positions.View(), mesh.indices.View(), {}, first));
    REQUIRE(BuildMeshClusters(mesh.positions.View(), mesh.indices.View(), {}, second));
    REQUIRE(first.clusters.Size() == second.clusters.Size());
    CHECK(platform::MemoryCompare(first.indices.Data(), second.indices.Data(),
                                  first.indices.Size() * sizeof(uint32)) == 0);
}

TEST(MeshClusterBuild_RejectsBadInput) {
    SystemAllocator allocator;
    MeshClusterList list(allocator);
    REQUIRE(BuildMeshClusters({}, {}, {}, list));
    CHECK(list.clusters.IsEmpty());
    TestMesh mesh(allocator);
    REQUIRE(AppendGrid(2, Vec3(), FlatHeight, mesh));
    const MeshClusterLimits cases[] = {MeshClusterLimits{257, 1, 128}, MeshClusterLimits{2, 1, 128},
                                       MeshClusterLimits{256, 0, 128},
                                       MeshClusterLimits{256, 129, 128},
                                       MeshClusterLimits{256, 96, 513}};
    for (const MeshClusterLimits& limits : cases) {
        auto built = BuildMeshClusters(mesh.positions.View(), mesh.indices.View(), limits, list);
        CHECK(!built);
        CHECK(list.clusters.IsEmpty());
    }

    mesh.indices[4] = 9;
    CHECK(!BuildMeshClusters(mesh.positions.View(), mesh.indices.View(), {}, list));
}

TEST(MeshClusterPartition_GroupsStayWithinTheLimit) {
    SystemAllocator allocator;
    TestMesh mesh(allocator);
    REQUIRE(AppendGrid(128, Vec3(), FlatHeight, mesh));
    // 정점을 나눠 가지지 않는 조각도 묶인다.
    REQUIRE(AppendGrid(64, Vec3(1000.0f, 0.0f, 0.0f), FlatHeight, mesh));
    MeshClusterList list(allocator);
    REQUIRE(BuildMeshClusters(mesh.positions.View(), mesh.indices.View(), {}, list));
    Array<uint32> groups(allocator);
    REQUIRE(groups.TryResize(list.clusters.Size()));
    auto count =
        PartitionMeshClusters(mesh.positions.View(), list.indices.View(), list.clusters.View(), 24,
                              Span<uint32>(groups.Data(), groups.Size()));
    REQUIRE(count);
    REQUIRE(count.Value() >= list.clusters.Size() / 32);
    Array<uint32> sizes(allocator);
    REQUIRE(sizes.TryResize(count.Value()));
    for (const uint32 group : groups) {
        REQUIRE(group < count.Value());
        ++sizes[group];
    }

    uint32 small = 0;
    for (const uint32 size : sizes) {
        CHECK(size >= 1);
        CHECK(size <= 32);
        small += size < 8 ? 1 : 0;
    }

    CHECK(small <= 2);
}

TEST(MeshClusterPartition_RejectsBadInput) {
    SystemAllocator allocator;
    TestMesh mesh(allocator);
    REQUIRE(AppendGrid(2, Vec3(), FlatHeight, mesh));
    const MeshCluster cluster{0, 8, 9};
    const MeshCluster outside{1, 8, 9};
    uint32 group = 7;
    const Span<const Vec3> positions = mesh.positions.View();
    const Span<const uint32> indices = mesh.indices.View();
    const Span<uint32> groups(&group, 1);
    auto one =
        PartitionMeshClusters(positions, indices, Span<const MeshCluster>(&cluster, 1), 24, groups);
    REQUIRE(one);
    CHECK(one.Value() == 1);
    CHECK(group == 0);
    CHECK(!PartitionMeshClusters(positions, indices, Span<const MeshCluster>(&cluster, 1), 0,
                                 groups));
    CHECK(!PartitionMeshClusters(positions, indices, Span<const MeshCluster>(&outside, 1), 24,
                                 groups));
    CHECK(!PartitionMeshClusters(positions, indices, {}, 24, groups));
}

TEST(MeshVertexOrder_KeepsTrianglesAndUsesVerticesInOrder) {
    SystemAllocator allocator;
    TestMesh mesh(allocator);
    REQUIRE(AppendSphere(24, 32, 10.0f, mesh));
    Array<uint32> ordered(allocator);
    REQUIRE(ordered.TryAppend(mesh.indices.View()));
    const auto vertexCount = static_cast<uint32>(mesh.positions.Size());
    REQUIRE(OptimizeTriangleOrder(Span<uint32>(ordered.Data(), ordered.Size()), vertexCount));
    CHECK(SameTriangles(mesh.indices.View(), ordered.View()));

    // 쓰이지 않는 정점 하나를 더한다.
    Array<uint32> newIndex(allocator);
    REQUIRE(newIndex.TryResize(vertexCount + 1));
    auto used =
        BuildVertexFetchOrder(ordered.View(), Span<uint32>(newIndex.Data(), newIndex.Size()));
    REQUIRE(used);
    CHECK(used.Value() == vertexCount);
    CHECK(newIndex[vertexCount] == MeshVertexUnused);
    uint32 next = 0;
    for (const uint32 index : ordered) {
        const uint32 moved = newIndex[index];
        CHECK(moved <= next);
        next = math::Max(next, moved + 1);
    }

    CHECK(next == vertexCount);
    CHECK(!OptimizeTriangleOrder(Span<uint32>(ordered.Data(), ordered.Size()), vertexCount - 1));
    CHECK(!OptimizeTriangleOrder(Span<uint32>(ordered.Data(), 4), vertexCount));
}

TEST(MeshVertexOrder_FindsSharedPositions) {
    const Vec3 positions[] = {Vec3(1.0f, 0.0f, 0.0f), Vec3(2.0f, 0.0f, 0.0f),
                              Vec3(1.0f, -0.0f, 0.0f), Vec3(2.0f, 0.0f, 1.0e-6f),
                              Vec3(2.0f, 0.0f, 0.0f)};
    uint32 first[5] = {};
    REQUIRE(FindSharedPositions(positions, first));
    const uint32 expected[] = {0, 1, 0, 3, 1};
    for (uint32 index = 0; index < 5; ++index) {
        CHECK(first[index] == expected[index]);
    }

    CHECK(!FindSharedPositions(positions, Span<uint32>(first, 4)));
}

} // namespace mesh_cluster_build_tests_file
