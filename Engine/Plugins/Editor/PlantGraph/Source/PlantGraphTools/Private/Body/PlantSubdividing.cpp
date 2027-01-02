// 마디를 나눠 점을 더한다(Docs/Design/Foliage 17.5절 — UE AddPointsToSkeleton,
// AddInterpolatedPointToCollection).
#include "PlantSubdividing.h"

#include "PlantBodyWork.h"
#include "PlantPointMixing.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <PlantGraphTools/Skeleton/PlantSkeletonTree.h>

namespace rocks::plant {

namespace {

// resolution이 1일 때 가장 긴 가지를 나누는 수다(UE와 같다).
constexpr float SectionsPerResolution = 10.0f;

class PlantSubdivider {
public:
    // baseRadii와 skeleton은 이 값보다 오래 산다.
    PlantSubdivider(Span<const float> baseRadii, PlantSkeleton& skeleton) noexcept
        : baseRadii_(baseRadii), skeleton_(skeleton),
          branchPoints_(skeleton.points.GetAllocator()) {
    }

    Result<void> Run(int32 resolution, Array<PlantBodyOrigin>& origins) noexcept {
        float longest = 0.0f;
        for (const PlantBranch& branch : skeleton_.branches) {
            const Span<const uint32> points = skeleton_.PointsOf(branch);
            longest = math::Max(longest, LengthAt(points[points.Size() - 1]) - LengthAt(points[0]));
        }

        spacing_ = longest / (SectionsPerResolution * static_cast<float>(resolution));
        const usize added = CountAdded();
        const usize grown = skeleton_.points.Size();
        if (added > PlantSkeletonTree::MaxPoints - math::Min(grown, PlantSkeletonTree::MaxPoints) ||
            added > NumericLimits<uint32>::Max() - skeleton_.nextBudNumber) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        if (auto reserved = Reserve(added, origins); !reserved) {
            return reserved;
        }

        for (usize point = 0; point < grown; ++point) {
            (void)origins.TryPushBack(PlantBodyOrigin{static_cast<uint32>(point), 0.0f});
        }

        for (usize index = 0; index < skeleton_.branches.Size(); ++index) {
            DivideBranch(index, origins);
        }

        skeleton_.branchPoints = Move(branchPoints_);
        return Result<void>::Success();
    }

private:
    float LengthAt(uint32 point) const noexcept {
        return skeleton_.points[point].lengthFromRoot;
    }

    // 마디를 나눌 수다. 나누지 않으면 1이다.
    uint32 SectionsBetween(uint32 from, uint32 to) const noexcept {
        const float sections = spacing_ > 0.0f ? (LengthAt(to) - LengthAt(from)) / spacing_ : 0.0f;
        const float most = static_cast<float>(PlantSkeletonTree::MaxPoints);
        return math::Max(static_cast<uint32>(math::Clamp(sections + 0.5f, 0.0f, most)), 1u);
    }

    usize CountAdded() const noexcept {
        usize added = 0;
        for (const PlantBranch& branch : skeleton_.branches) {
            const Span<const uint32> points = skeleton_.PointsOf(branch);
            for (usize at = 1; at < points.Size(); ++at) {
                added += SectionsBetween(points[at - 1], points[at]) - 1;
            }
        }

        return added;
    }

    Result<void> Reserve(usize added, Array<PlantBodyOrigin>& origins) noexcept {
        const usize total = skeleton_.points.Size() + added;
        hasGrowth_ = !skeleton_.growth.IsEmpty();
        origins.Clear();
        auto reserved = origins.TryReserve(total);
        if (reserved) {
            reserved = branchPoints_.TryReserve(skeleton_.branchPoints.Size() + added);
        }

        if (reserved) {
            reserved = skeleton_.points.TryReserve(total);
        }

        if (reserved && hasGrowth_) {
            reserved = skeleton_.growth.TryReserve(total);
        }

        return reserved;
    }

    // 자리는 모두 Reserve가 잡아 두었다.
    void DivideBranch(usize index, Array<PlantBodyOrigin>& origins) noexcept {
        const PlantBranch before = skeleton_.branches[index];
        const Span<const uint32> points = skeleton_.PointsOf(before);
        const usize first = branchPoints_.Size();
        (void)branchPoints_.TryPushBack(points[0]);
        for (usize at = 1; at < points.Size(); ++at) {
            const uint32 from = points[at - 1];
            const uint32 to = points[at];
            const bool isShared = at == 1 && !before.IsTrunk();
            const uint32 sections = SectionsBetween(from, to);
            for (uint32 section = 1; section < sections; ++section) {
                const float along = static_cast<float>(section) / static_cast<float>(sections);
                (void)branchPoints_.TryPushBack(static_cast<uint32>(skeleton_.points.Size()));
                (void)origins.TryPushBack(PlantBodyOrigin{from, along});
                AddPoint(from, to, isShared ? baseRadii_[index] : skeleton_.points[from].radius,
                         isShared ? to : from, along);
            }

            (void)branchPoints_.TryPushBack(to);
        }

        PlantBranch& after = skeleton_.branches[index];
        after.firstPoint = static_cast<uint32>(first);
        after.pointCount = static_cast<uint32>(branchPoints_.Size() - first);
    }

    void AddPoint(uint32 from, uint32 to, float fromRadius, uint32 own, float along) noexcept {
        PlantPoint point =
            MixPlantPoints(skeleton_.points[from], fromRadius, skeleton_.points[to], along);
        point.budNumber = skeleton_.nextBudNumber++;
        (void)skeleton_.points.TryPushBack(point);
        if (hasGrowth_) {
            const PlantBudGrowth bud = MixPlantGrowth(skeleton_.growth[from], skeleton_.growth[own],
                                                      skeleton_.growth[to], along);
            (void)skeleton_.growth.TryPushBack(bud);
        }
    }

    Span<const float> baseRadii_;
    PlantSkeleton& skeleton_;
    Array<uint32> branchPoints_;
    float spacing_ = 0.0f;
    bool hasGrowth_ = false;
};

} // namespace

Result<void> SubdividePlant(int32 resolution, Span<const float> baseRadii, PlantSkeleton& skeleton,
                            Array<PlantBodyOrigin>& origins) noexcept {
    return PlantSubdivider(baseRadii, skeleton).Run(resolution, origins);
}

} // namespace rocks::plant
