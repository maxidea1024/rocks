// 메시의 점을 줄인다(Docs/Design/Foliage 17.6절 — UE ComputePointGradients,
// PerformPathSimplification).
#include "PlantReducing.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/VectorUtility.h>

namespace rocks::plant {

namespace {

constexpr float MetersPerCentimeter = 0.01f;
// 곧은 식물의 점도 소수의 오차만큼 벗어난다. 이보다(cm) 작으면 곧은 것이다.
constexpr float StraightTolerance = 0.001f;

// start와 end를 지나는 끝없는 직선에서 벗어난 거리다.
float DistanceToLine(const Vec3& point, const Vec3& start, const Vec3& end) noexcept {
    const Vec3 along = (end - start).NormalizedOr(Vec3());
    const Vec3 offset = point - start;
    return (offset - along * Dot(offset, along)).Length();
}

class PointReducer {
public:
    PointReducer(const PlantMeshDetailSettings& settings, const PlantDetailValues& values,
                 Span<const float> baseRadii, PlantSkeleton& skeleton,
                 Array<bool>& removed) noexcept
        : settings_(settings), values_(values), baseRadii_(baseRadii), skeleton_(skeleton),
          removed_(removed), fixed_(skeleton.points.GetAllocator()),
          kept_(skeleton.points.GetAllocator()) {
    }

    Result<void> Run(const PlantSkeletonTree& tree) noexcept {
        auto sized = removed_.TryResize(skeleton_.points.Size());
        if (sized) {
            sized = fixed_.TryResize(skeleton_.points.Size());
        }

        if (sized) {
            sized = kept_.TryReserve(skeleton_.branchPoints.Size());
        }

        if (!sized || (settings_.pointRemoval <= 0.0f && settings_.segmentReduction <= 0.0f &&
                       settings_.shortestSegment <= 0.0f)) {
            return sized;
        }

        for (usize index = 0; index < skeleton_.branches.Size(); ++index) {
            const Span<const uint32> points = skeleton_.PointsOf(skeleton_.branches[index]);
            fixed_[points[0]] = true;
            fixed_[points[points.Size() - 1]] = true;
        }

        RemoveThinPoints();
        if (settings_.segmentReduction > 0.0f) {
            RemoveStraightPoints();
        }

        for (const uint32 index : tree.Order()) {
            const PlantBranch& branch = skeleton_.branches[index];
            const Span<const uint32> points = skeleton_.PointsOf(branch);
            RestoreLongSegments(points);
            RemoveShortSegments(points);
            FlattenRemoved(points, branch.IsTrunk() ? Radius(points[0]) : baseRadii_[index]);
        }

        return Result<void>::Success();
    }

private:
    const Vec3& Position(uint32 point) const noexcept {
        return skeleton_.points[point].position;
    }

    float Radius(uint32 point) const noexcept {
        return skeleton_.points[point].radius;
    }

    float LengthAt(uint32 point) const noexcept {
        return skeleton_.points[point].lengthFromRoot;
    }

    void RemoveThinPoints() noexcept {
        const float thickest = values_.ThickestRadius();
        if (settings_.pointRemoval <= 0.0f) {
            return;
        }

        for (usize index = 0; index < skeleton_.points.Size(); ++index) {
            const uint32 point = static_cast<uint32>(index);
            const float kept = values_.RadiusShare(Radius(point)) + values_.PlaceRetention(point);
            removed_[point] =
                !fixed_[point] && kept * thickest * MetersPerCentimeter < settings_.pointRemoval;
        }
    }

    // 빠지지 않는 점 둘을 잇는 직선에서 그 사이의 점이 벗어난 가장 먼 거리다.
    float MostDeviation() const noexcept {
        float most = 0.0f;
        for (const PlantBranch& branch : skeleton_.branches) {
            const Span<const uint32> points = skeleton_.PointsOf(branch);
            usize start = 0;
            for (usize end = 1; end < points.Size(); ++end) {
                if (!fixed_[points[end]]) {
                    continue;
                }

                for (usize at = start + 1; at < end; ++at) {
                    most = math::Max(most,
                                     DistanceToLine(Position(points[at]), Position(points[start]),
                                                    Position(points[end])));
                }

                start = end;
            }
        }

        return most;
    }

    void RemoveStraightPoints() noexcept {
        const float most = MostDeviation();
        const float unit = most > StraightTolerance ? 1.0f / most : 0.0f;
        const float step = settings_.segmentReduction * settings_.segmentReduction /
                           static_cast<float>(settings_.reductionAccuracy);
        for (const PlantBranch& branch : skeleton_.branches) {
            kept_.Clear();
            for (const uint32 point : skeleton_.PointsOf(branch)) {
                if (!removed_[point]) {
                    (void)kept_.TryPushBack(point);
                }
            }

            for (int32 pass = 1; pass <= settings_.reductionAccuracy; ++pass) {
                RemoveStraightPass(unit, step * static_cast<float>(pass));
            }
        }
    }

    // 남은 점을 kept_의 앞으로 모으며 본다. 빠진 점의 다음 점은 빠진 점의 앞과 잇는다.
    void RemoveStraightPass(float unit, float limit) noexcept {
        if (kept_.Size() < 3) {
            return;
        }

        usize last = 0;
        for (usize at = 1; at + 1 < kept_.Size(); ++at) {
            const uint32 point = kept_[at];
            if (!fixed_[point]) {
                const float deviation =
                    DistanceToLine(Position(point), Position(kept_[last]), Position(kept_[at + 1]));
                const float guard =
                    settings_.retentionImpact *
                    (values_.RadiusRetention(Radius(point)) + values_.PlaceRetention(point));
                if (math::Min(deviation * unit, 1.0f) + guard < limit) {
                    removed_[point] = true;
                    continue;
                }
            }

            kept_[++last] = point;
        }

        kept_[last + 1] = kept_[kept_.Size() - 1];
        (void)kept_.TryResize(last + 2);
    }

    void RestoreLongSegments(Span<const uint32> points) noexcept {
        usize last = 0;
        for (usize at = 1; at < points.Size(); ++at) {
            if (at - 1 > last &&
                LengthAt(points[at]) - LengthAt(points[last]) > settings_.longestSegment) {
                last = at - 1;
                removed_[points[last]] = false;
            }

            if (!removed_[points[at]]) {
                last = at;
            }
        }
    }

    void RemoveShortSegments(Span<const uint32> points) noexcept {
        float last = LengthAt(points[0]);
        for (usize at = 1; at < points.Size(); ++at) {
            const uint32 point = points[at];
            if (removed_[point]) {
                continue;
            }

            const float length = LengthAt(point);
            if (!fixed_[point] && length - last < settings_.shortestSegment) {
                removed_[point] = true;
            } else {
                last = length;
            }
        }
    }

    // 빠진 점을 남은 마디 위로 옮긴다. base는 가지가 시작하는 굵기다.
    void FlattenRemoved(Span<const uint32> points, float base) noexcept {
        usize start = 0;
        for (usize end = 1; end < points.Size(); ++end) {
            if (removed_[points[end]]) {
                continue;
            }

            const PlantPoint& from = skeleton_.points[points[start]];
            const PlantPoint& to = skeleton_.points[points[end]];
            const float fromRadius = start == 0 ? base : from.radius;
            const float length = to.lengthFromRoot - from.lengthFromRoot;
            for (usize at = start + 1; at < end; ++at) {
                PlantPoint& point = skeleton_.points[points[at]];
                const float along =
                    length > 0.0f ? (point.lengthFromRoot - from.lengthFromRoot) / length : 0.0f;
                point.position = Lerp(from.position, to.position, along);
                point.radius = math::Lerp(fromRadius, to.radius, along);
            }

            start = end;
        }
    }

    const PlantMeshDetailSettings& settings_;
    const PlantDetailValues& values_;
    Span<const float> baseRadii_;
    PlantSkeleton& skeleton_;
    Array<bool>& removed_;
    // 빠지지 않는 점이다.
    Array<bool> fixed_;
    Array<uint32> kept_;
};

} // namespace

Result<void> ReducePlantPoints(const PlantMeshDetailSettings& settings,
                               const PlantDetailValues& values, const PlantSkeletonTree& tree,
                               Span<const float> baseRadii, PlantSkeleton& skeleton,
                               Array<bool>& removed) noexcept {
    return PointReducer(settings, values, baseRadii, skeleton, removed).Run(tree);
}

} // namespace rocks::plant
