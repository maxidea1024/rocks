// 메시를 만들기 전의 굵기(Docs/Design/Foliage 17.4절 — UE ApplyDaVinciRule,
// ApplyBranchGenerationRamps, ApplyMinRadius, ApplyBranchGenerationScales).
#include "PlantThickness.h"

#include "../Edits/PlantMeasures.h"
#include "PlantBodyWork.h"

#include <Core/Containers/HashMap.h>
#include <Core/Math/Interval.h>
#include <Core/Math/MathUtility.h>

namespace rocks::plant {

namespace {

// 식물마다 가장 굵게 쌓인 값을 뿌리의 굵기로 놓고 섞는다.
Result<void> ApplyDaVinci(float strength, const PlantSkeletonTree& tree,
                          PlantSkeleton& skeleton) noexcept {
    if (!skeleton.HasGrowth()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const Span<const uint32> order = tree.Order();
    // 가지 하나를 그 아래까지 마치고 다음으로 가는 차례이므로 식물 하나는 이어져 있다.
    for (usize begin = 0; begin < order.Size();) {
        usize end = begin + 1;
        while (end < order.Size() && !skeleton.branches[order[end]].IsTrunk()) {
            ++end;
        }

        float most = 0.0f;
        for (usize at = begin; at < end; ++at) {
            for (const uint32 point : skeleton.PointsOf(skeleton.branches[order[at]])) {
                most = math::Max(most, skeleton.growth[point].meristem.daVinci);
            }
        }

        const float root =
            skeleton.points[skeleton.PointsOf(skeleton.branches[order[begin]])[0]].radius;
        for (usize at = begin; at < end && most > 0.0f; ++at) {
            const PlantBranch& branch = skeleton.branches[order[at]];
            const Span<const uint32> points = skeleton.PointsOf(branch);
            for (usize own = FirstOwnPoint(branch); own < points.Size(); ++own) {
                const float share =
                    math::Max(skeleton.growth[points[own]].meristem.daVinci, 0.0f) / most;
                float& radius = skeleton.points[points[own]].radius;
                radius = math::Lerp(radius, share * root, strength);
            }
        }

        begin = end;
    }

    return Result<void>::Success();
}

// 세대마다 가장 가는 값과 굵은 값이다. 세대의 점이 없으면 min이 max보다 크다. 세대의 번호는 이어져
// 있지 않을 수 있다.
using GenerationRanges = HashMap<uint32, Interval<float>>;

Result<void> MeasureGenerations(const PlantSkeleton& skeleton, GenerationRanges& ranges) noexcept {
    for (const PlantBranch& branch : skeleton.branches) {
        auto found = ranges.FindOrAdd(uint32{branch.generation},
                                      Interval<float>(NumericLimits<float>::Max(), 0.0f));
        if (!found) {
            return Result<void>::Failure(found.Error());
        }

        Interval<float>& range = *found.Value().value;
        const Span<const uint32> points = skeleton.PointsOf(branch);
        for (usize own = FirstOwnPoint(branch); own < points.Size(); ++own) {
            const float radius = skeleton.points[points[own]].radius;
            range.min = math::Min(range.min, radius);
            range.max = math::Max(range.max, radius);
        }
    }

    return Result<void>::Success();
}

// 목록에서 세대의 항목이다. 마지막 항목은 그 뒤의 모든 세대에 쓴다.
usize EntryOfGeneration(uint32 generation, usize count) noexcept {
    return math::Min(static_cast<usize>(generation), count) - 1;
}

Result<void> ApplyGenerationRamps(const Array<PlantRadiusRampSettings>& ramps,
                                  PlantSkeleton& skeleton) noexcept {
    GenerationRanges ranges(skeleton.points.GetAllocator());
    if (auto measured = MeasureGenerations(skeleton, ranges); !measured) {
        return measured;
    }

    for (const PlantBranch& branch : skeleton.branches) {
        const Interval<float> range = *ranges.Find(branch.generation);
        if (!(range.max > range.min)) {
            continue;
        }

        const TangentCurve& curve = ramps[EntryOfGeneration(branch.generation, ramps.Size())].curve;
        const Span<const uint32> points = skeleton.PointsOf(branch);
        for (usize own = FirstOwnPoint(branch); own < points.Size(); ++own) {
            float& radius = skeleton.points[points[own]].radius;
            const float shaped =
                math::Lerp(range.min, range.max, curve.Evaluate(FractionWithin(range, radius)));
            radius = math::IsFinite(shaped) ? math::Max(shaped, 0.0f) : 0.0f;
        }
    }

    return Result<void>::Success();
}

// 가장 가는 점이 가장 굵은 점의 fraction이 되게 모두를 고르게 올린다.
void RaiseThinPoints(float fraction, PlantSkeleton& skeleton) noexcept {
    Interval<float> range(NumericLimits<float>::Max(), 0.0f);
    for (const PlantPoint& point : skeleton.points) {
        range.min = math::Min(range.min, point.radius);
        range.max = math::Max(range.max, point.radius);
    }

    const float least = range.max * fraction;
    if (range.min >= least) {
        return;
    }

    for (PlantPoint& point : skeleton.points) {
        point.radius = math::Lerp(least, range.max, FractionWithin(range, point.radius));
    }
}

void ScaleGenerations(const Array<float>& scales, PlantSkeleton& skeleton) noexcept {
    for (const PlantBranch& branch : skeleton.branches) {
        const float scale = scales[EntryOfGeneration(branch.generation, scales.Size())];
        const Span<const uint32> points = skeleton.PointsOf(branch);
        for (usize own = FirstOwnPoint(branch); own < points.Size(); ++own) {
            skeleton.points[points[own]].radius *= scale;
        }
    }
}

} // namespace

Result<void> ShapePlantThickness(const PlantBranchRadiusSettings& settings,
                                 const PlantSkeletonTree& tree, PlantSkeleton& skeleton) noexcept {
    if (skeleton.points.IsEmpty()) {
        return Result<void>::Success();
    }

    if (settings.daVinciStrength > 0.0f) {
        if (auto applied = ApplyDaVinci(settings.daVinciStrength, tree, skeleton); !applied) {
            return applied;
        }
    }

    if (!settings.generationRamps.IsEmpty()) {
        if (auto applied = ApplyGenerationRamps(settings.generationRamps, skeleton); !applied) {
            return applied;
        }
    }

    if (settings.minRadius > 0.0f) {
        RaiseThinPoints(settings.minRadius, skeleton);
    }

    if (!settings.generationScales.IsEmpty()) {
        ScaleGenerations(settings.generationScales, skeleton);
    }

    return Result<void>::Success();
}

Result<void> MeasureBaseRadii(const PlantSkeletonTree& tree, const PlantSkeleton& skeleton,
                              Array<float>& out) noexcept {
    out.Clear();
    if (auto sized = out.TryResize(skeleton.branches.Size()); !sized) {
        return sized;
    }

    for (usize index = 0; index < skeleton.branches.Size(); ++index) {
        const PlantBranch& branch = skeleton.branches[index];
        out[index] = branch.IsTrunk()
                         ? skeleton.points[skeleton.PointsOf(branch)[0]].radius
                         : BranchBaseRadius(skeleton, tree, static_cast<uint32>(index));
    }

    return Result<void>::Success();
}

} // namespace rocks::plant
