#include "PlantHullDistance.h"

#include <Cloth/ConvexHullTriangles.h>
#include <Core/Math/MathUtility.h>

// 볼록 껍질까지의 거리다(Docs/Design/Foliage 17.6절).
namespace rocks::plant {

namespace {

// 이만큼의 점마다 취소를 본다.
constexpr usize HullPointsPerBatch = 512;

struct HullPlane {
    // 바깥을 본다.
    Vec3d normal;
    double distance = 0.0;
};

// 가지의 끝들과 뿌리를 싼 볼록 껍질의 면이다. 납작해서 껍질이 없으면 비었다.
Result<void> BuildHullPlanes(const PlantSkeleton& skeleton, Array<HullPlane>& planes) noexcept {
    Allocator& allocator = planes.GetAllocator();
    Array<Vec3> corners(allocator);
    if (auto reserved = corners.TryReserve(skeleton.branches.Size() * 2); !reserved) {
        return reserved;
    }

    for (const PlantBranch& branch : skeleton.branches) {
        const Span<const uint32> points = skeleton.PointsOf(branch);
        (void)corners.TryPushBack(skeleton.points[points[points.Size() - 1]].position);
        if (branch.IsTrunk()) {
            (void)corners.TryPushBack(skeleton.points[points[0]].position);
        }
    }

    Array<uint32> triangles(allocator);
    auto built = BuildConvexHullTriangles(corners.View(), triangles);
    if (!built) {
        return Result<void>::Failure(built.Error());
    }

    if (auto reserved = planes.TryReserve(triangles.Size() / 3); !reserved) {
        return reserved;
    }

    for (usize at = 0; at + 2 < triangles.Size(); at += 3) {
        const Vec3d a(corners[triangles[at]]);
        const Vec3d b(corners[triangles[at + 1]]);
        const Vec3d c(corners[triangles[at + 2]]);
        // 엔진의 감김에서는 이 차례의 외적이 바깥을 본다.
        if (auto normal = Cross(c - a, b - a).TryNormalize(); normal) {
            (void)planes.TryPushBack(HullPlane{normal.Value(), Dot(normal.Value(), a)});
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> MeasurePlantHullDistance(const PlantSkeleton& skeleton, const PlantBodyWork& work,
                                      Array<float>& distances) noexcept {
    Array<HullPlane> planes(work.allocator);
    auto built = BuildHullPlanes(skeleton, planes);
    if (built) {
        built = distances.TryResize(skeleton.points.Size());
    }

    if (!built) {
        return built;
    }

    if (planes.IsEmpty()) {
        for (float& distance : distances) {
            distance = 0.0f;
        }

        return built;
    }

    return work.ForEach(
        distances.Size(), HullPointsPerBatch, [&](usize begin, usize end) noexcept -> ErrorCode {
            for (usize point = begin; point < end; ++point) {
                const Vec3d place(skeleton.points[point].position);
                double outside = -NumericLimits<double>::Max();
                for (const HullPlane& plane : planes) {
                    outside = math::Max(outside, Dot(plane.normal, place) - plane.distance);
                }

                distances[point] = static_cast<float>(math::Abs(outside));
            }

            return ErrorCode::None;
        });
}

} // namespace rocks::plant
