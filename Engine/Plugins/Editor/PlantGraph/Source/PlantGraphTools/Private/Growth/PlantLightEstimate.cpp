// 모양에서 어림한 빛(Docs/Design/Foliage 17.18절).
#include "PlantLightEstimate.h"

#include "../Body/PlantHullDistance.h"
#include "PlantBranchLight.h"

#include <PlantGraphTools/Skeleton/PlantSkeletonTree.h>

namespace rocks::plant {

namespace {

Result<void> EstimateBuds(const PlantBodyWork& work, PlantSkeleton& skeleton) noexcept {
    Array<float> distances(work.allocator);
    if (auto measured = MeasurePlantHullDistance(skeleton, work, distances); !measured) {
        return measured;
    }

    float deepest = 0.0f;
    float lowest = skeleton.points[0].position.z;
    float highest = lowest;
    for (usize point = 0; point < skeleton.points.Size(); ++point) {
        deepest = math::Max(deepest, distances[point]);
        lowest = math::Min(lowest, skeleton.points[point].position.z);
        highest = math::Max(highest, skeleton.points[point].position.z);
    }

    const float height = highest - lowest;
    for (usize point = 0; point < skeleton.points.Size(); ++point) {
        const float shell = deepest > 0.0f ? 1.0f - distances[point] / deepest : 1.0f;
        const float above =
            height > 0.0f ? (skeleton.points[point].position.z - lowest) / height : 1.0f;
        PlantBudLight& light = skeleton.growth[point].light;
        light.available = shell * above;
        light.collision = 0.0f;
    }

    return Result<void>::Success();
}

// 가지 하나의 눈이 받는 빛의 평균이다. 싹트지 않은 눈이 있으면 그것들만 본다.
float AverageLightOf(const PlantSkeleton& skeleton, Span<const uint32> buds) noexcept {
    double waiting = 0.0;
    double all = 0.0;
    uint32 count = 0;
    for (const uint32 bud : buds) {
        const PlantBudGrowth& growth = skeleton.growth[bud];
        all += growth.light.available;
        if (!growth.status.isTriggered) {
            waiting += growth.light.available;
            ++count;
        }
    }

    return static_cast<float>(count > 0 ? waiting / count : all / static_cast<double>(buds.Size()));
}

Result<void> EstimateBranches(Allocator& allocator, PlantSkeleton& skeleton) noexcept {
    PlantSkeletonTree tree(allocator);
    PlantSkeletonFault fault = PlantSkeletonFault::None;
    if (auto built = tree.Build(skeleton, fault); !built) {
        return built;
    }

    // 가지마다 그 아래 가지들의 값이다.
    Array<PlantBranchLight> below(allocator);
    if (auto sized = below.TryResize(skeleton.branches.Size()); !sized) {
        return sized;
    }

    const Span<const uint32> order = tree.Order();
    for (usize at = order.Size(); at-- > 0;) {
        const uint32 index = order[at];
        const PlantBranch& branch = skeleton.branches[index];
        const Span<const uint32> points = skeleton.PointsOf(branch);
        const Span<const uint32> buds =
            points.Slice(FirstOwnPoint(branch), points.Size() - FirstOwnPoint(branch));
        PlantBranchLight values = below[index];
        if (!buds.IsEmpty()) {
            values.Add(AverageLightOf(skeleton, buds));
        }

        if (values.count == 0) {
            continue;
        }

        const float light = values.Light();
        for (const uint32 bud : buds) {
            skeleton.growth[bud].light.branch = light;
        }

        if (!branch.IsTrunk()) {
            PlantBranchLight& parent = below[tree.Parent(index)];
            parent.Add(below[index]);
            parent.Add(light);
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> EstimatePlantLight(const PlantBodyWork& work, PlantSkeleton& skeleton) noexcept {
    if (skeleton.points.IsEmpty() || !skeleton.HasGrowth()) {
        return Result<void>::Success();
    }

    if (auto done = EstimateBuds(work, skeleton); !done) {
        return done;
    }

    return EstimateBranches(work.allocator, skeleton);
}

} // namespace rocks::plant
