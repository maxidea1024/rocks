// 뼈대 고치기 계산이 함께 쓰는 잰 값이다(Docs/Design/Foliage 15.4절).
#include "PlantMeasures.h"

#include <Core/Math/MathUtility.h>

namespace rocks::plant {

float FractionWithin(Interval<float> range, float value) noexcept {
    const float size = range.max - range.min;
    if (size == 0.0f) {
        return value >= range.max ? 1.0f : 0.0f;
    }

    return math::Clamp((value - range.min) / size, 0.0f, 1.0f);
}

Result<void> MeasurePlantGradient(const PlantSkeleton& skeleton, const PlantSkeletonTree& tree,
                                  Array<float>& out) noexcept {
    out.Clear();
    if (auto sized = out.TryResize(skeleton.points.Size()); !sized) {
        return sized;
    }

    for (const uint32 index : tree.Order()) {
        const PlantBranch& branch = skeleton.branches[index];
        const Span<const uint32> points = skeleton.PointsOf(branch);
        const float base = branch.IsTrunk() ? 1.0f : out[points[0]];
        for (usize at = branch.IsTrunk() ? 0 : 1; at < points.Size(); ++at) {
            const float along = points.Size() > 1
                                    ? static_cast<float>(at) / static_cast<float>(points.Size() - 1)
                                    : 0.0f;
            out[points[at]] = base * (1.0f - along);
        }
    }

    return Result<void>::Success();
}

float BranchBaseRadius(const PlantSkeleton& skeleton, const PlantSkeletonTree& tree,
                       uint32 branch) noexcept {
    const Span<const uint32> points = skeleton.PointsOf(skeleton.branches[branch]);
    const float junction = skeleton.points[points[0]].radius;
    if (points.Size() < 2) {
        return junction;
    }

    const float first = skeleton.points[points[1]].radius;
    const float step = points.Size() > 2 ? first - skeleton.points[points[2]].radius : 0.0f;
    const float radius = first + step / math::Pi<float>;
    if (radius > 0.0f) {
        return radius;
    }

    // 굵기가 0인 가지다. 부모가 그 자리에서 가늘어지는 만큼을 쓴다.
    const uint32 attach = tree.AttachIndex(branch);
    if (attach == 0) {
        return junction * 0.8f;
    }

    const Span<const uint32> above = skeleton.PointsOf(skeleton.branches[tree.Parent(branch)]);
    return math::Max(skeleton.points[above[attach - 1]].radius - junction, 0.0f);
}

} // namespace rocks::plant
