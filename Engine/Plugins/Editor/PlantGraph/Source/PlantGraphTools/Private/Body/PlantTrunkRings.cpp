// 가지마다 놓을 고리(Docs/Design/Foliage 17.6, 17.7절 — UE ComputeMeshDivisions).
#include "PlantTrunkRings.h"

#include <Core/Math/MathUtility.h>

namespace rocks::plant {

namespace {

// 이보다(cm) 가는 끝은 막지 않는다. 반씩 줄이면 막는 고리가 모두 0이 된다.
constexpr float ThinnestCapped = 1.0e-6f;

// 두 고리 사이의 삼각형 수다. 굵기가 0인 고리 쪽에 두 정점이 놓이는 것은 만들지 않는다.
uint32 TrianglesBetween(const PlantTrunkRing& below, const PlantTrunkRing& above) noexcept {
    return (below.radius > 0.0f ? below.divisions : 0) +
           (above.radius > 0.0f ? above.divisions : 0);
}

// 가지마다 놓을 고리를 정한다.
class RingPlanner {
public:
    RingPlanner(const PlantTrunkMeshInputs& inputs, Array<PlantTrunkRing>& rings,
                Array<PlantTrunkRings>& ranges) noexcept
        : inputs_(inputs), rings_(rings), ranges_(ranges) {
    }

    // mesh.parts의 구간까지 쓴다.
    Result<void> Run(PlantTrunkMesh& mesh) noexcept {
        const usize count = inputs_.skeleton.branches.Size();
        auto reserved = rings_.TryReserve(inputs_.skeleton.branchPoints.Size());
        if (reserved) {
            reserved = ranges_.TryResize(count);
        }

        if (reserved) {
            reserved = mesh.parts.TryResize(count);
        }

        if (!reserved) {
            return reserved;
        }

        usize vertices = 0;
        usize triangles = 0;
        for (usize index = 0; index < count; ++index) {
            PlanBranch(index);
            PlantTrunkPart& part = mesh.parts[index];
            part.slot = inputs_.materials[index].slot;
            part.firstVertex = static_cast<uint32>(vertices);
            part.firstIndex = static_cast<uint32>(triangles * 3);
            const usize oldVertices = vertices;
            const usize oldTriangles = triangles;
            CountBranch(ranges_[index], vertices, triangles);
            if (vertices > PlantTrunkMesh::MaxVertices) {
                return Result<void>::Failure(ErrorCode::CapacityExceeded);
            }

            part.vertexCount = static_cast<uint32>(vertices - oldVertices);
            part.indexCount = static_cast<uint32>((triangles - oldTriangles) * 3);
        }

        auto sized = mesh.vertices.TryResize(vertices);
        if (!sized) {
            return sized;
        }

        return mesh.indices.TryResize(triangles * 3);
    }

private:
    void PlanBranch(usize index) noexcept {
        const PlantSkeleton& skeleton = inputs_.skeleton;
        const PlantBranch& branch = skeleton.branches[index];
        const Span<const uint32> points = skeleton.PointsOf(branch);
        PlantTrunkRings& range = ranges_[index];
        range.first = rings_.Size();
        bool isThick = false;
        for (usize at = 0; at < points.Size(); ++at) {
            if (inputs_.removed[points[at]]) {
                continue;
            }

            const PlantPoint& point = skeleton.points[points[at]];
            PlantTrunkRing ring;
            ring.position = point.position;
            ring.radius = at == 0 ? inputs_.baseRadii[index] : point.radius;
            ring.lengthFromRoot = point.lengthFromRoot;
            ring.point = points[at];
            ring.divisions = DivisionsOf(ring);
            if (rings_.Size() > range.first && rings_.Last().position == ring.position &&
                rings_.Last().radius == ring.radius) {
                continue;
            }

            isThick = isThick || ring.radius > 0.0f;
            (void)rings_.TryPushBack(ring);
        }

        if (rings_.Size() - range.first < 2 || !isThick) {
            (void)rings_.TryResize(range.first);
        }

        range.count = rings_.Size() - range.first;
        range.isCapped =
            range.count > 0 && inputs_.settings.addEndCaps && rings_.Last().radius > ThinnestCapped;
    }

    uint32 DivisionsOf(const PlantTrunkRing& ring) const noexcept {
        const float least = static_cast<float>(inputs_.settings.minDivisions);
        const float most = math::Max(static_cast<float>(inputs_.settings.maxDivisions), least);
        const float share = inputs_.values.DivisionShare(ring.point, ring.radius);
        return static_cast<uint32>(math::Lerp(least, most, share) + 0.5f);
    }

    void CountBranch(const PlantTrunkRings& range, usize& vertices,
                     usize& triangles) const noexcept {
        for (usize at = 0; at < range.count; ++at) {
            const PlantTrunkRing& ring = rings_[range.first + at];
            vertices += ring.divisions + 1;
            if (at > 0) {
                triangles += TrianglesBetween(rings_[range.first + at - 1], ring);
            }
        }

        if (range.isCapped) {
            const uint32 divisions = rings_[range.first + range.count - 1].divisions;
            vertices += static_cast<usize>(divisions + 1) * PlantCapRings;
            // 끝점에 모이는 고리에는 삼각형이 반만 있다.
            triangles += static_cast<usize>(divisions) * (PlantCapRings * 2 - 1);
        }
    }

    const PlantTrunkMeshInputs& inputs_;
    Array<PlantTrunkRing>& rings_;
    Array<PlantTrunkRings>& ranges_;
};

} // namespace

Result<void> PlanTrunkRings(const PlantTrunkMeshInputs& inputs, Array<PlantTrunkRing>& rings,
                            Array<PlantTrunkRings>& branches, PlantTrunkMesh& mesh) noexcept {
    return RingPlanner(inputs, rings, branches).Run(mesh);
}

} // namespace rocks::plant
