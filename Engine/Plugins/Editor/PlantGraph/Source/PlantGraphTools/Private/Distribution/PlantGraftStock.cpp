// 붙일 작은 나무의 정리(Docs/Design/Foliage 17.18절).
#include "PlantGraftStock.h"

#include "../Body/PlantBodyWork.h"

#include <Core/Math/MathUtility.h>

namespace rocks::plant {

PlantGraftStock::PlantGraftStock(Allocator& allocator) noexcept
    : plants_(allocator), points_(allocator), branches_(allocator), firstRanks_(allocator),
      pointRanks_(allocator), branchRanks_(allocator) {
}

Result<void> PlantGraftStock::Build(Span<const PlantGraftSource> sources) noexcept {
    sources_ = sources;
    for (usize source = 0; source < sources.Size(); ++source) {
        const PlantSkeleton* const skeleton = sources[source].skeleton;
        auto done = firstRanks_.TryPushBack(
            {static_cast<uint32>(pointRanks_.Size()), static_cast<uint32>(branchRanks_.Size())});
        if (done && skeleton == nullptr) {
            Plant mask;
            mask.source = static_cast<uint32>(source);
            mask.isMask = true;
            done = plants_.TryPushBack(mask);
        } else if (done) {
            done = pointRanks_.TryResize(pointRanks_.Size() + skeleton->points.Size());
            if (done) {
                done = branchRanks_.TryResize(branchRanks_.Size() + skeleton->branches.Size());
            }

            if (done) {
                done = AddPlants(static_cast<uint32>(source));
            }
        }

        if (!done) {
            return done;
        }
    }

    return Result<void>::Success();
}

Result<void> PlantGraftStock::AddPlants(uint32 source) noexcept {
    const PlantSkeleton& skeleton = *sources_[source].skeleton;
    const Span<const uint32> order = sources_[source].tree->Order();
    // 가지 하나를 그 아래까지 마치고 다음으로 가는 차례이므로 식물 하나는 이어져 있다.
    for (usize begin = 0; begin < order.Size();) {
        usize end = begin + 1;
        while (end < order.Size() && !skeleton.branches[order[end]].IsTrunk()) {
            ++end;
        }

        const Span<const uint32> trunk = skeleton.PointsOf(skeleton.branches[order[begin]]);
        if (trunk.Size() >= 2) {
            Plant plant;
            plant.source = source;
            plant.trunk = order[begin];
            plant.root = trunk[0];
            plant.firstPoint = static_cast<uint32>(points_.Size());
            plant.firstBranch = static_cast<uint32>(branches_.Size());
            for (usize at = 1; at < trunk.Size(); ++at) {
                plant.length += Distance(skeleton.points[trunk[at - 1]].position,
                                         skeleton.points[trunk[at]].position);
            }

            // 씨앗인 첫 점이 가장 오래된 눈이다.
            plant.years = skeleton.HasGrowth() ? skeleton.growth[plant.root].development.budAge : 0;
            pointRanks_[firstRanks_[source].points + plant.root] = AtRoot;
            for (usize at = begin; at < end; ++at) {
                if (auto added = AddBranch(order[at], plant); !added) {
                    return added;
                }
            }

            if (auto added = plants_.TryPushBack(plant); !added) {
                return added;
            }
        }

        begin = end;
    }

    return Result<void>::Success();
}

Result<void> PlantGraftStock::AddBranch(uint32 branch, Plant& plant) noexcept {
    const PlantSkeleton& skeleton = SkeletonOf(plant);
    branchRanks_[firstRanks_[plant.source].branches + branch] = plant.branchCount++;
    if (auto added = branches_.TryPushBack(branch); !added) {
        return added;
    }

    const Span<const uint32> points = skeleton.PointsOf(skeleton.branches[branch]);
    // 줄기의 첫 점도 붙는 점이 된다.
    for (usize at = 1; at < points.Size(); ++at) {
        const uint32 point = points[at];
        pointRanks_[firstRanks_[plant.source].points + point] = plant.pointCount++;
        if (auto added = points_.TryPushBack(point); !added) {
            return added;
        }

        if (skeleton.HasGrowth()) {
            const PlantBudGrowth& bud = skeleton.growth[point];
            plant.years = math::Max(plant.years, bud.development.budAge);
            plant.daVinci += at == 1 && points[0] == plant.root ? bud.meristem.daVinci : 0.0f;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::plant
