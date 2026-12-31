#include "PolyteClusterAppend.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>

#include "PolyteSphereMath.h"

namespace rocks::polyte_build {

namespace {

namespace polyte_cluster_append {

// cluster를 이보다 작게는 크기 때문에 나누지 않는다(2.3절).
constexpr uint32 MinTriangles = 96;

} // namespace polyte_cluster_append

} // namespace

void MeasurePolyteCluster(const PolyteClusterSet& set, PolyteCluster& cluster) noexcept {
    const Span<const Vec3> positions = set.Positions(cluster);
    cluster.boxMin = positions[0];
    cluster.boxMax = positions[0];
    for (const Vec3& position : positions) {
        cluster.boxMin =
            Vec3(math::Min(cluster.boxMin.x, position.x), math::Min(cluster.boxMin.y, position.y),
                 math::Min(cluster.boxMin.z, position.z));
        cluster.boxMax =
            Vec3(math::Max(cluster.boxMax.x, position.x), math::Max(cluster.boxMax.y, position.y),
                 math::Max(cluster.boxMax.z, position.z));
    }

    cluster.sphere = EnclosePoints(positions);
    cluster.lodSphere = cluster.sphere;
    cluster.surfaceArea = 0.0f;
    const Span<const uint8> triangles = set.Triangles(cluster);
    float edgeSquared = 0.0f;
    for (usize first = 0; first < triangles.Size(); first += 3) {
        const Vec3& a = positions[triangles[first]];
        const Vec3& b = positions[triangles[first + 1]];
        const Vec3& c = positions[triangles[first + 2]];
        edgeSquared = math::Max(edgeSquared, (b - a).LengthSquared());
        edgeSquared = math::Max(edgeSquared, (c - b).LengthSquared());
        edgeSquared = math::Max(edgeSquared, (a - c).LengthSquared());
        cluster.surfaceArea += TriangleArea(a, b, c);
    }

    cluster.edgeLength = math::Sqrt(edgeSquared);
}

MeshClusterLimits PolyteClusterLimits() noexcept {
    MeshClusterLimits limits;
    limits.maxVertices = PolyteClusterMaxVertices;
    limits.minTriangles = polyte_cluster_append::MinTriangles;
    limits.maxTriangles = PolyteClusterMaxTriangles;
    return limits;
}

Result<void> AppendPolyteClusters(const WorkMesh& work, const MeshClusterList& list,
                                  PolyteClusterSet& set, PolyteDagIssue& issue) noexcept {
    Allocator& allocator = work.positions.GetAllocator();
    const usize stride = work.format.Stride();
    // 정점마다 마지막으로 쓴 cluster와 그 안의 번호다.
    Array<uint32> usedBy(allocator);
    Array<uint8> local(allocator);
    if (!FillArray(usedBy, work.VertexCount(), NumericLimits<uint32>::Max()) ||
        !FillArray(local, work.VertexCount(), uint8{0})) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < list.clusters.Size(); ++index) {
        const MeshCluster& source = list.clusters[index];
        const Span<const uint32> corners =
            list.indices.View().Slice(static_cast<usize>(source.firstTriangle) * 3,
                                      static_cast<usize>(source.triangleCount) * 3);

        // 섹션 번호로 늘어놓는다. 같은 섹션 안의 차례는 지킨다.
        uint16 sections[PolyteClusterMaxTriangles] = {};
        uint8 order[PolyteClusterMaxTriangles] = {};
        for (uint32 triangle = 0; triangle < source.triangleCount; ++triangle) {
            const auto section = static_cast<uint16>(
                TriangleSection(work, &corners[static_cast<usize>(triangle) * 3]));
            uint32 at = triangle;
            for (; at != 0 && sections[at - 1] > section; --at) {
                sections[at] = sections[at - 1];
                order[at] = order[at - 1];
            }

            sections[at] = section;
            order[at] = static_cast<uint8>(triangle);
        }

        uint32 sectionCount = 1;
        for (uint32 triangle = 1; triangle < source.triangleCount; ++triangle) {
            sectionCount += sections[triangle] != sections[triangle - 1] ? 1 : 0;
        }

        if (sectionCount > PolyteClusterMaxSections) {
            issue = PolyteDagIssue::TooManyMaterials;
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        PolyteCluster cluster;
        cluster.firstVertex = static_cast<uint32>(set.positions.Size());
        cluster.firstTriangle = static_cast<uint32>(set.triangleSections.Size());
        cluster.triangleCount = source.triangleCount;
        for (uint32 at = 0; at < source.triangleCount; ++at) {
            for (uint32 corner = 0; corner < 3; ++corner) {
                const uint32 vertex = corners[static_cast<usize>(order[at]) * 3 + corner];
                if (usedBy[vertex] != index) {
                    usedBy[vertex] = static_cast<uint32>(index);
                    local[vertex] = static_cast<uint8>(cluster.vertexCount);
                    ++cluster.vertexCount;
                    if (!set.positions.TryPushBack(work.positions[vertex]) ||
                        !set.attributes.TryAppend(
                            work.attributes.View().Slice(vertex * stride, stride))) {
                        return Result<void>::Failure(ErrorCode::OutOfMemory);
                    }
                }

                if (!set.triangles.TryPushBack(local[vertex])) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }
            }
        }

        if (!set.triangleSections.TryAppend(Span<const uint16>(sections, source.triangleCount))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        MeasurePolyteCluster(set, cluster);
        if (!set.clusters.TryPushBack(cluster)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

Result<void> AppendCluster(const PolyteClusterSet& from, const PolyteCluster& cluster,
                           PolyteClusterSet& to) noexcept {
    PolyteCluster moved = cluster;
    moved.firstVertex = static_cast<uint32>(to.positions.Size());
    moved.firstTriangle = static_cast<uint32>(to.triangleSections.Size());
    moved.firstBrick = static_cast<uint32>(to.bricks.Size());
    moved.firstVoxel = static_cast<uint32>(to.voxelShapes.Size());
    if (!to.positions.TryAppend(from.Positions(cluster)) ||
        !to.attributes.TryAppend(from.Attributes(cluster)) ||
        !to.triangles.TryAppend(from.Triangles(cluster)) ||
        !to.triangleSections.TryAppend(from.TriangleSections(cluster)) ||
        !to.bricks.TryAppend(from.Bricks(cluster)) ||
        !to.voxelShapes.TryAppend(from.VoxelShapes(cluster)) || !to.clusters.TryPushBack(moved)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

Result<void> AppendClusterSet(const PolyteClusterSet& from, PolyteClusterSet& to) noexcept {
    for (const PolyteCluster& cluster : from.clusters) {
        if (auto appended = AppendCluster(from, cluster, to); !appended) {
            return appended;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::polyte_build
