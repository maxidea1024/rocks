// 메시의 촘촘함을 정하는 값(Docs/Design/Foliage 17.6절 — UE ComputePointHullGradient,
// ComputePointMainTrunkGradient, ComputePointGroundGradient, ComputePointScaleGradient).
#include "PlantDetailValues.h"

#include "../Edits/PlantMeasures.h"

#include <Cloth/ConvexHullTriangles.h>
#include <Core/Math/Interval.h>
#include <Core/Math/MathUtility.h>

namespace rocks::plant {

namespace {

// 이만큼의 점마다 취소를 본다.
constexpr usize PointsPerBatch = 512;

// 곡선은 사람이 그린 것이라 비유한 값이 나올 수 있다.
float EvaluateDetail(const TangentCurve& curve, float at) noexcept {
    const float value = curve.Evaluate(at);
    return math::IsFinite(value) ? value : 0.0f;
}

// 거리를 가장 가까운 점이 0, 가장 먼 점이 1인 값으로 바꾼다. 모두 같으면 0이다.
void NormalizeDistances(Array<float>& distances) noexcept {
    Interval<float> range(NumericLimits<float>::Max(), 0.0f);
    for (const float distance : distances) {
        range.min = math::Min(range.min, distance);
        range.max = math::Max(range.max, distance);
    }

    for (float& distance : distances) {
        distance = range.max > range.min ? FractionWithin(range, distance) : 0.0f;
    }
}

struct HullPlane {
    // 바깥을 본다.
    Vec3d normal;
    double distance = 0.0;
};

struct TrunkSegment {
    Vec3 start;
    Vec3 end;
};

float DistanceToSegment(const Vec3& point, const TrunkSegment& segment) noexcept {
    const Vec3 along = segment.end - segment.start;
    const float size = Dot(along, along);
    const float at =
        size > 0.0f ? math::Clamp(Dot(point - segment.start, along) / size, 0.0f, 1.0f) : 0.0f;
    return Distance(point, segment.start + along * at);
}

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

Result<void> PlantDetailValues::Measure(const PlantMeshDetailSettings& settings,
                                        const PlantSkeleton& skeleton,
                                        const PlantSkeletonTree& tree,
                                        const PlantBodyWork& work) noexcept {
    settings_ = &settings;
    thickest_ = 0.0f;
    for (const PlantPoint& point : skeleton.points) {
        thickest_ = math::Max(thickest_, point.radius);
    }

    if (settings.hullRetention > 0.0f) {
        if (auto measured = MeasureHull(skeleton, work); !measured) {
            return measured;
        }
    }

    if (settings.trunkRetention > 0.0f) {
        if (auto measured = MeasureTrunk(skeleton, tree, work); !measured) {
            return measured;
        }
    }

    return settings.groundRetention > 0.0f ? MeasureGround(skeleton) : Result<void>::Success();
}

Result<void> PlantDetailValues::MeasureHull(const PlantSkeleton& skeleton,
                                            const PlantBodyWork& work) noexcept {
    Array<HullPlane> planes(work.allocator);
    auto built = BuildHullPlanes(skeleton, planes);
    if (built) {
        built = hull_.TryResize(skeleton.points.Size());
    }

    if (!built || planes.IsEmpty()) {
        return built;
    }

    auto measured = work.ForEach(
        hull_.Size(), PointsPerBatch, [&](usize begin, usize end) noexcept -> ErrorCode {
            for (usize point = begin; point < end; ++point) {
                const Vec3d place(skeleton.points[point].position);
                double outside = -NumericLimits<double>::Max();
                for (const HullPlane& plane : planes) {
                    outside = math::Max(outside, Dot(plane.normal, place) - plane.distance);
                }

                hull_[point] = static_cast<float>(math::Abs(outside));
            }

            return ErrorCode::None;
        });
    NormalizeDistances(hull_);
    return measured;
}

Result<void> PlantDetailValues::MeasureTrunk(const PlantSkeleton& skeleton,
                                             const PlantSkeletonTree& tree,
                                             const PlantBodyWork& work) noexcept {
    // 가지마다 그 식물의 1세대 마디들이 segments에서 놓인 구간이다.
    struct SegmentRange {
        usize first = 0;
        usize end = 0;
    };

    Array<TrunkSegment> segments(work.allocator);
    Array<SegmentRange> ranges(work.allocator);
    auto sized = trunk_.TryResize(skeleton.points.Size());
    if (sized) {
        sized = ranges.TryResize(skeleton.branches.Size());
    }

    if (sized) {
        sized = segments.TryReserve(skeleton.branchPoints.Size());
    }

    if (!sized) {
        return sized;
    }

    // 식물 하나의 가지는 이 차례에서 이어져 있다.
    const Span<const uint32> order = tree.Order();
    for (usize begin = 0; begin < order.Size();) {
        SegmentRange range{segments.Size(), segments.Size()};
        usize end = begin;
        do {
            const PlantBranch& branch = skeleton.branches[order[end]];
            if (TipGeneration(skeleton, branch) == 1) {
                const Span<const uint32> points = skeleton.PointsOf(branch);
                for (usize at = 1; at < points.Size(); ++at) {
                    (void)segments.TryPushBack(
                        TrunkSegment{skeleton.points[points[at - 1]].position,
                                     skeleton.points[points[at]].position});
                }
            }

            ++end;
        } while (end < order.Size() && !skeleton.branches[order[end]].IsTrunk());

        range.end = segments.Size();
        for (usize at = begin; at < end; ++at) {
            ranges[order[at]] = range;
        }

        begin = end;
    }

    auto measured = work.ForEach(
        skeleton.branches.Size(), 1, [&](usize begin, usize end) noexcept -> ErrorCode {
            for (usize index = begin; index < end; ++index) {
                const PlantBranch& branch = skeleton.branches[index];
                const SegmentRange range = ranges[index];
                // 1세대의 점은 0이다.
                if (TipGeneration(skeleton, branch) == 1 || range.first == range.end) {
                    continue;
                }

                const Span<const uint32> points = skeleton.PointsOf(branch);
                for (usize at = FirstOwnPoint(branch); at < points.Size(); ++at) {
                    // 점 하나가 식물의 모든 1세대 마디를 본다.
                    if (work.cancel.IsCancellationRequested()) {
                        return ErrorCode::Cancelled;
                    }

                    float nearest = NumericLimits<float>::Max();
                    for (usize segment = range.first; segment < range.end; ++segment) {
                        nearest = math::Min(nearest,
                                            DistanceToSegment(skeleton.points[points[at]].position,
                                                              segments[segment]));
                    }

                    trunk_[points[at]] = nearest;
                }
            }

            return ErrorCode::None;
        });
    NormalizeDistances(trunk_);
    return measured;
}

Result<void> PlantDetailValues::MeasureGround(const PlantSkeleton& skeleton) noexcept {
    if (auto sized = ground_.TryResize(skeleton.points.Size()); !sized) {
        return sized;
    }

    float lowest = NumericLimits<float>::Max();
    for (const PlantPoint& point : skeleton.points) {
        lowest = math::Min(lowest, point.position.z);
    }

    for (usize point = 0; point < skeleton.points.Size(); ++point) {
        ground_[point] = skeleton.points[point].position.z - lowest;
    }

    NormalizeDistances(ground_);
    return Result<void>::Success();
}

float PlantDetailValues::RadiusShare(float radius) const noexcept {
    return thickest_ > 0.0f ? math::Clamp(radius / thickest_, 0.0f, 1.0f) : 0.0f;
}

float PlantDetailValues::PlaceRetention(uint32 point) const noexcept {
    float kept = 0.0f;
    if (!hull_.IsEmpty()) {
        kept += EvaluateDetail(settings_->hullCurve, hull_[point]) * settings_->hullRetention;
    }

    if (!trunk_.IsEmpty()) {
        kept += EvaluateDetail(settings_->trunkCurve, trunk_[point]) * settings_->trunkRetention;
    }

    if (!ground_.IsEmpty()) {
        kept += EvaluateDetail(settings_->groundCurve, ground_[point]) * settings_->groundRetention;
    }

    return kept;
}

float PlantDetailValues::RadiusRetention(float radius) const noexcept {
    return EvaluateDetail(settings_->radiusCurve, 1.0f - RadiusShare(radius)) *
           settings_->radiusRetention;
}

float PlantDetailValues::DivisionShare(uint32 point, float radius) const noexcept {
    float share = EvaluateDetail(settings_->radiusCurve, 1.0f - RadiusShare(radius));
    const auto blend = [point, &share](const Array<float>& values, const TangentCurve& curve,
                                       float retention) noexcept {
        if (!values.IsEmpty()) {
            share *= math::Lerp(1.0f, EvaluateDetail(curve, values[point]), retention);
        }
    };
    blend(hull_, settings_->hullCurve, settings_->hullRetention);
    blend(trunk_, settings_->trunkCurve, settings_->trunkRetention);
    blend(ground_, settings_->groundCurve, settings_->groundRetention);
    return math::Clamp(share, 0.0f, 1.0f);
}

} // namespace rocks::plant
