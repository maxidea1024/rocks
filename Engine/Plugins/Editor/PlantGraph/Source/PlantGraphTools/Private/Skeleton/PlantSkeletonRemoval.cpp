// 뼈대에서 점과 가지를 뺀다(Docs/Design/Foliage 15.2절).
#include <Base/NumericLimits.h>
#include <Core/Move.h>
#include <PlantGraphTools/Skeleton/PlantSkeletonRemoval.h>

namespace rocks::plant {

namespace {

constexpr uint32 RemovedPoint = NumericLimits<uint32>::Max();

usize CountKept(Span<const uint32> points, Span<const bool> removePoints) noexcept {
    usize kept = 0;
    for (const uint32 point : points) {
        kept += removePoints[point] ? 0 : 1;
    }

    return kept;
}

bool IsGone(const PlantSkeleton& skeleton, const PlantSkeletonTree& tree, uint32 index,
            Span<const bool> removePoints, Span<const bool> removeBranches,
            Span<const bool> gone) noexcept {
    const PlantBranch& branch = skeleton.branches[index];
    const Span<const uint32> points = skeleton.PointsOf(branch);
    const usize kept = CountKept(points, removePoints);
    if (removeBranches[index] || kept == 0) {
        return true;
    }

    return !branch.IsTrunk() && (gone[tree.Parent(index)] || removePoints[points[0]] ||
                                 (kept == 1 && points.Size() > 1));
}

} // namespace

Result<void> RemoveFromPlantSkeleton(PlantSkeleton& skeleton, const PlantSkeletonTree& tree,
                                     Span<const bool> removePoints,
                                     Span<const bool> removeBranches) noexcept {
    const usize pointCount = skeleton.points.Size();
    const usize branchCount = skeleton.branches.Size();
    if (removePoints.Size() != pointCount || removeBranches.Size() != branchCount ||
        tree.Order().Size() != branchCount) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = skeleton.points.GetAllocator();
    Array<bool> gone(allocator);
    Array<uint32> places(allocator);
    PlantSkeleton kept(allocator);
    kept.nextBudNumber = skeleton.nextBudNumber;
    kept.nextBranchNumber = skeleton.nextBranchNumber;
    if (auto sized = gone.TryResize(branchCount); !sized) {
        return sized;
    }

    if (auto sized = places.TryResize(pointCount); !sized) {
        return sized;
    }

    for (uint32& place : places) {
        place = RemovedPoint;
    }

    for (const uint32 index : tree.Order()) {
        gone[index] = IsGone(skeleton, tree, index, removePoints, removeBranches, gone.View());
        if (gone[index]) {
            continue;
        }

        for (const uint32 point : skeleton.PointsOf(skeleton.branches[index])) {
            // 남은 점이라는 표시다. 번호는 아래에서 정한다.
            places[point] = removePoints[point] ? RemovedPoint : 0;
        }
    }

    for (usize index = 0; index < pointCount; ++index) {
        if (places[index] == RemovedPoint) {
            continue;
        }

        places[index] = static_cast<uint32>(kept.points.Size());
        if (auto added = kept.points.TryPushBack(skeleton.points[index]); !added) {
            return added;
        }

        if (!skeleton.growth.IsEmpty()) {
            if (auto added = kept.growth.TryPushBack(skeleton.growth[index]); !added) {
                return added;
            }
        }
    }

    for (usize index = 0; index < branchCount; ++index) {
        if (gone[index]) {
            continue;
        }

        PlantBranch branch = skeleton.branches[index];
        branch.firstPoint = static_cast<uint32>(kept.branchPoints.Size());
        for (const uint32 point : skeleton.PointsOf(skeleton.branches[index])) {
            if (places[point] == RemovedPoint) {
                continue;
            }

            if (auto added = kept.branchPoints.TryPushBack(places[point]); !added) {
                return added;
            }
        }

        branch.pointCount = static_cast<uint32>(kept.branchPoints.Size()) - branch.firstPoint;
        if (auto added = kept.branches.TryPushBack(branch); !added) {
            return added;
        }
    }

    skeleton = Move(kept);
    return Result<void>::Success();
}

} // namespace rocks::plant
