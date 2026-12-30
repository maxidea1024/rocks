#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <MeshReduction/MeshClusterBuild.h>
#include <Platform/FloatingPointEnvironment.h>

#include "MeshReductionRuntime.h"

#include <meshoptimizer.h>

namespace rocks {
namespace {

constexpr uint32 ClusterVertexLimit = 256;
constexpr uint32 ClusterTriangleLimit = 512;
// 예상 크기의 이 배를 넘게 퍼진 cluster는 최소 삼각형 수를 채웠을 때 끊는다(라이브러리 예제의
// 래스터용 값).
constexpr float ClusterSplitFactor = 2.0f;

struct ClusterBuildJob {
    Span<const Vec3> positions;
    Span<const uint32> indices;
    MeshClusterLimits limits;
    Span<meshopt_Meshlet> meshlets;
    Span<uint32> vertices;
    Span<uint8> triangles;
    usize count = 0;
};

void RunClusterBuild(void* context) noexcept {
    ClusterBuildJob& job = *static_cast<ClusterBuildJob*>(context);
    job.count = meshopt_buildMeshletsFlex(
        job.meshlets.Data(), job.vertices.Data(), job.triangles.Data(), job.indices.Data(),
        job.indices.Size(), mesh_reduction::PositionData(job.positions), job.positions.Size(),
        sizeof(Vec3), job.limits.maxVertices, job.limits.minTriangles, job.limits.maxTriangles,
        0.0f, ClusterSplitFactor);
    for (usize index = 0; index < job.count; ++index) {
        const meshopt_Meshlet& meshlet = job.meshlets[index];
        meshopt_optimizeMeshlet(job.vertices.Data() + meshlet.vertex_offset,
                                job.triangles.Data() + meshlet.triangle_offset,
                                meshlet.triangle_count, meshlet.vertex_count);
    }
}

struct ClusterPartitionJob {
    Span<const Vec3> positions;
    // 위치가 같은 정점을 첫 정점으로 바꾼 index다.
    Span<const uint32> indices;
    Span<const uint32> indexCounts;
    Span<const Vec3> centers;
    uint32 targetSize = 0;
    Span<uint32> groups;
    // 묶음마다의 대표 자리와 새 번호다(cluster 수만큼 잡는다).
    Span<Vec3> groupPoints;
    Span<uint32> order;
    usize count = 0;
};

void RunClusterPartition(void* context) noexcept {
    ClusterPartitionJob& job = *static_cast<ClusterPartitionJob*>(context);
    job.count = meshopt_partitionClusters(job.groups.Data(), job.indices.Data(), job.indices.Size(),
                                          job.indexCounts.Data(), job.indexCounts.Size(),
                                          mesh_reduction::PositionData(job.positions),
                                          job.positions.Size(), sizeof(Vec3), job.targetSize);

    // 묶음에 자리 순서로 번호를 다시 매긴다. 어느 cluster의 가운데를 대표로 써도 된다.
    for (usize cluster = 0; cluster < job.groups.Size(); ++cluster) {
        job.groupPoints[job.groups[cluster]] = job.centers[cluster];
    }

    meshopt_spatialSortRemap(job.order.Data(), &job.groupPoints[0].x, job.count, sizeof(Vec3));
    for (uint32& group : job.groups) {
        group = job.order[group];
    }
}

Vec3 ClusterCenter(Span<const Vec3> positions, Span<const uint32> indices) noexcept {
    Vec3 low = positions[indices[0]];
    Vec3 high = low;
    for (const uint32 index : indices) {
        const Vec3& position = positions[index];
        low = Vec3(math::Min(low.x, position.x), math::Min(low.y, position.y),
                   math::Min(low.z, position.z));
        high = Vec3(math::Max(high.x, position.x), math::Max(high.y, position.y),
                    math::Max(high.z, position.z));
    }

    // 더한 값이 넘치지 않게 절반을 먼저 구한다.
    return low * 0.5f + high * 0.5f;
}

} // namespace

Result<void> BuildMeshClusters(Span<const Vec3> positions, Span<const uint32> indices,
                               const MeshClusterLimits& limits, MeshClusterList& out) noexcept {
    out.clusters.Clear();
    out.indices.Clear();
    if (limits.maxVertices < 3 || limits.maxVertices > ClusterVertexLimit ||
        limits.minTriangles == 0 || limits.minTriangles > limits.maxTriangles ||
        limits.maxTriangles > ClusterTriangleLimit ||
        !mesh_reduction::ValidMeshInput(positions, indices)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (indices.IsEmpty()) {
        return Result<void>::Success();
    }

    mesh_reduction::EnsureMeshOptimizerRuntime();
    Allocator& allocator = out.indices.GetAllocator();
    Array<meshopt_Meshlet> meshlets(allocator);
    Array<uint32> vertices(allocator);
    Array<uint8> triangles(allocator);
    const usize bound =
        meshopt_buildMeshletsBound(indices.Size(), limits.maxVertices, limits.minTriangles);
    if (!meshlets.TryResize(bound) || !vertices.TryResize(indices.Size()) ||
        !triangles.TryResize(indices.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    ClusterBuildJob job;
    job.positions = positions;
    job.indices = indices;
    job.limits = limits;
    job.meshlets = meshlets.View();
    job.vertices = vertices.View();
    job.triangles = triangles.View();
    platform::RunWithDeterministicFloatingPoint(&RunClusterBuild, &job);
    if (!out.clusters.TryReserve(job.count) || !out.indices.TryReserve(indices.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < job.count; ++index) {
        const meshopt_Meshlet& meshlet = meshlets[index];
        MeshCluster cluster;
        cluster.firstTriangle = static_cast<uint32>(out.indices.Size() / 3);
        cluster.triangleCount = meshlet.triangle_count;
        cluster.vertexCount = meshlet.vertex_count;
        (void)out.clusters.TryPushBack(cluster);
        for (usize corner = 0; corner < static_cast<usize>(meshlet.triangle_count) * 3; ++corner) {
            const uint8 local = triangles[meshlet.triangle_offset + corner];
            (void)out.indices.TryPushBack(vertices[meshlet.vertex_offset + local]);
        }
    }

    return Result<void>::Success();
}

Result<uint32> PartitionMeshClusters(Span<const Vec3> positions, Span<const uint32> indices,
                                     Span<const MeshCluster> clusters, uint32 targetSize,
                                     Span<uint32> groups) noexcept {
    if (targetSize == 0 || groups.Size() != clusters.Size() ||
        !mesh_reduction::ValidMeshInput(positions, indices)) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    usize indexCount = 0;
    for (const MeshCluster& cluster : clusters) {
        const uint64 end = static_cast<uint64>(cluster.firstTriangle) + cluster.triangleCount;
        if (cluster.triangleCount == 0 || end * 3 > indices.Size()) {
            return Result<uint32>::Failure(ErrorCode::InvalidArgument);
        }

        indexCount += static_cast<usize>(cluster.triangleCount) * 3;
    }

    if (clusters.IsEmpty()) {
        return Result<uint32>::Success(0u);
    }

    mesh_reduction::EnsureMeshOptimizerRuntime();
    Allocator& allocator = mesh_reduction::ReductionAllocator();
    Array<uint32> owners(allocator);
    Array<uint32> shared(allocator);
    Array<uint32> counts(allocator);
    Array<Vec3> centers(allocator);
    Array<Vec3> points(allocator);
    Array<uint32> order(allocator);
    if (!owners.TryResize(positions.Size()) || !shared.TryReserve(indexCount) ||
        !counts.TryReserve(clusters.Size()) || !centers.TryReserve(clusters.Size()) ||
        !points.TryResize(clusters.Size()) || !order.TryResize(clusters.Size())) {
        return Result<uint32>::Failure(ErrorCode::OutOfMemory);
    }

    // 속성만 다른 정점도 이웃으로 보이게 위치가 같은 첫 정점으로 바꾼다.
    meshopt_generatePositionRemap(owners.Data(), mesh_reduction::PositionData(positions),
                                  positions.Size(), sizeof(Vec3));
    for (const MeshCluster& cluster : clusters) {
        const Span<const uint32> own(indices.Data() + static_cast<usize>(cluster.firstTriangle) * 3,
                                     static_cast<usize>(cluster.triangleCount) * 3);
        for (const uint32 index : own) {
            (void)shared.TryPushBack(owners[index]);
        }

        (void)counts.TryPushBack(static_cast<uint32>(own.Size()));
        (void)centers.TryPushBack(ClusterCenter(positions, own));
    }

    ClusterPartitionJob job;
    job.positions = positions;
    job.indices = shared.View();
    job.indexCounts = counts.View();
    job.centers = centers.View();
    job.targetSize = targetSize;
    job.groups = groups;
    job.groupPoints = points.View();
    job.order = order.View();
    platform::RunWithDeterministicFloatingPoint(&RunClusterPartition, &job);
    return Result<uint32>::Success(static_cast<uint32>(job.count));
}

} // namespace rocks
