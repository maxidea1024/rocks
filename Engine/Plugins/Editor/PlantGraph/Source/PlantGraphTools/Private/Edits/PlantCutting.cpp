#include "PlantCutting.h"

#include "PlantMeasures.h"

#include <Core/Math/MathUtility.h>

// 가지를 도중에서 자른다(Docs/Design/Foliage 15.4, 16.9절).
namespace rocks::plant {

PlantPoint PlantPointBetween(const PlantPoint& from, const PlantPoint& to,
                             float fraction) noexcept {
    PlantPoint made = to;
    made.position = Lerp(from.position, to.position, fraction);
    made.radius = math::Lerp(from.radius, to.radius, fraction);
    made.lengthFromRoot = math::Lerp(from.lengthFromRoot, to.lengthFromRoot, fraction);
    made.lengthFromSeed = math::Lerp(from.lengthFromSeed, to.lengthFromSeed, fraction);
    return made;
}

float CutPlantBranch(const PlantSkeleton& source, const PlantSkeletonTree& tree,
                     const PlantBranchCut& cut, PlantSkeleton& skeleton,
                     PlantRemovalMarks& marks) noexcept {
    const PlantBranch& branch = source.branches[cut.branch];
    const Span<const uint32> points = source.PointsOf(branch);
    for (const uint32 child : tree.Children(cut.branch)) {
        if (tree.AttachIndex(child) >= cut.point) {
            marks.branches[child] = true;
        }
    }

    for (usize at = cut.point + 1; at < points.Size(); ++at) {
        marks.points[points[at]] = true;
    }

    const uint32 last = points[cut.point];
    skeleton.points[last] =
        PlantPointBetween(source.points[points[cut.point - 1]], source.points[last], cut.fraction);

    // 남은 점의 굵기를 남은 점 수의 비율로 줄인다.
    const float ratio =
        (static_cast<float>(cut.point) + cut.fraction) / static_cast<float>(points.Size());
    const float base = source.points[points[0]].radius;
    const float tip = source.points[last].radius;
    const float newTip = skeleton.points[last].radius * ratio;
    for (usize at = branch.IsTrunk() ? 0 : 1; at <= cut.point; ++at) {
        const float fraction =
            FractionWithin(Interval<float>(tip, base), source.points[points[at]].radius);
        skeleton.points[points[at]].radius = math::Lerp(newTip, base * ratio, fraction);
    }

    return ratio;
}

} // namespace rocks::plant
