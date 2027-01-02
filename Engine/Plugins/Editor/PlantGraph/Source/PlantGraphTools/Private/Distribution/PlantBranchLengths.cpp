// 가지의 길이와 식물의 비율(Docs/Design/Foliage 17.13절).
#include "PlantBranchLengths.h"

#include <Core/Math/MathUtility.h>

namespace rocks::plant {

Result<void> PlantBranchLengths::Measure(const PlantSiteSource& source) noexcept {
    const PlantSkeleton& skeleton = source.skeleton;
    const usize count = skeleton.branches.Size();
    auto sized = along.TryResize(skeleton.points.Size());
    if (sized) {
        sized = lengths.TryResize(count);
    }

    if (sized) {
        sized = bases.TryResize(count);
    }

    if (!sized) {
        return sized;
    }

    double total = 0.0;
    longest = 0.0f;
    for (const uint32 index : source.tree.Order()) {
        const PlantBranch& branch = skeleton.branches[index];
        const Span<const uint32> points = skeleton.PointsOf(branch);
        bases[index] = 0.0f;
        if (branch.IsTrunk()) {
            along[points[0]] = 0.0f;
        } else {
            const uint32 parent = source.tree.Parent(index);
            const float before = source.tree.AttachIndex(index) == 0 ? 0.0f : along[points[0]];
            if (lengths[parent] > 0.0f) {
                bases[index] =
                    math::Clamp(PlantGradient(parent, before / lengths[parent]), 0.0f, 1.0f);
            } else {
                bases[index] = bases[parent];
            }
        }

        double length = 0.0;
        for (usize at = 1; at < points.Size(); ++at) {
            length += Distance(skeleton.points[points[at - 1]].position,
                               skeleton.points[points[at]].position);
            along[points[at]] = static_cast<float>(length);
        }

        lengths[index] = static_cast<float>(length);
        if (!math::IsFinite(lengths[index])) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        longest = math::Max(longest, lengths[index]);
        total += length;
    }

    average = count > 0 ? static_cast<float>(total / static_cast<double>(count)) : 0.0f;
    return Result<void>::Success();
}

} // namespace rocks::plant
