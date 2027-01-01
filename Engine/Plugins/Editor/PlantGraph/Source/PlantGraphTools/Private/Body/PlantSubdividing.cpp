// 마디를 나눠 점을 더한다(Docs/Design/Foliage 17.5절 — UE AddPointsToSkeleton,
// AddInterpolatedPointToCollection).
#include "PlantSubdividing.h"

#include "PlantBodyWork.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <PlantGraphTools/Skeleton/PlantSkeletonTree.h>

namespace rocks::plant {

namespace {

// resolution이 1일 때 가장 긴 가지를 나누는 수다(UE와 같다).
constexpr float SectionsPerResolution = 10.0f;

int32 LerpCount(int32 from, int32 to, float along) noexcept {
    const float value = math::Lerp(static_cast<float>(from), static_cast<float>(to), along);
    return static_cast<int32>(math::Floor(value + 0.5f));
}

Vec3 LerpDirection(const Vec3& from, const Vec3& to, float along) noexcept {
    return Lerp(from, to, along).NormalizedOr(from);
}

// own은 가지의 것인 앞 점이고, 가지의 첫 마디면 둘째 점이다. 방향과 발달은 거기서, 나머지는 부모의
// 것일 수 있는 from에서 섞는다.
PlantBudGrowth LerpGrowth(const PlantBudGrowth& from, const PlantBudGrowth& own,
                          const PlantBudGrowth& to, float along) noexcept {
    PlantBudGrowth bud;
    bud.directions.apical = LerpDirection(own.directions.apical, to.directions.apical, along);
    bud.directions.axillary = LerpDirection(own.directions.axillary, to.directions.axillary, along);
    bud.directions.lightOptimal =
        LerpDirection(own.directions.lightOptimal, to.directions.lightOptimal, along);
    bud.directions.lightSuboptimal =
        LerpDirection(own.directions.lightSuboptimal, to.directions.lightSuboptimal, along);
    bud.directions.guide = LerpDirection(own.directions.guide, to.directions.guide, along);
    bud.directions.up = LerpDirection(own.directions.up, to.directions.up, along);

    const PlantBudDevelopment& first = own.development;
    const PlantBudDevelopment& last = to.development;
    bud.development.generation = LerpCount(first.generation, last.generation, along);
    bud.development.budAge = LerpCount(first.budAge, last.budAge, along);
    bud.development.branchAge = LerpCount(first.branchAge, last.branchAge, along);
    bud.development.ageSenescence = LerpCount(first.ageSenescence, last.ageSenescence, along);
    bud.development.lightSenescence = LerpCount(first.lightSenescence, last.lightSenescence, along);
    bud.development.relativeBudAge = LerpCount(first.relativeBudAge, last.relativeBudAge, along);

    const auto blend = [along](float a, float b) noexcept { return math::Lerp(a, b, along); };
    bud.hormones.apical = blend(from.hormones.apical, to.hormones.apical);
    bud.hormones.axillary = blend(from.hormones.axillary, to.hormones.axillary);
    bud.hormones.axillaryInhibition =
        blend(from.hormones.axillaryInhibition, to.hormones.axillaryInhibition);
    bud.hormones.radical = blend(from.hormones.radical, to.hormones.radical);
    bud.hormones.ethylene = blend(from.hormones.ethylene, to.hormones.ethylene);
    bud.hormones.cytokinin = blend(from.hormones.cytokinin, to.hormones.cytokinin);

    bud.light.available = blend(from.light.available, to.light.available);
    bud.light.resource = blend(from.light.resource, to.light.resource);
    bud.light.branch = blend(from.light.branch, to.light.branch);
    bud.light.collision = blend(from.light.collision, to.light.collision);

    bud.meristem.multiplier = blend(from.meristem.multiplier, to.meristem.multiplier);
    bud.meristem.inactive = blend(from.meristem.inactive, to.meristem.inactive);
    bud.meristem.daVinci = blend(from.meristem.daVinci, to.meristem.daVinci);
    bud.meristem.parentDot = blend(from.meristem.parentDot, to.meristem.parentDot);
    bud.meristem.degradation = blend(from.meristem.degradation, to.meristem.degradation);

    bud.seedRadius = blend(from.seedRadius, to.seedRadius);
    bud.seedRadiusRatio = blend(from.seedRadiusRatio, to.seedRadiusRatio);
    bud.status.isAxillary = true;
    bud.status.isTriggered = true;
    bud.status.numTriggered = 1;
    return bud;
}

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
        const PlantPoint& a = skeleton_.points[from];
        const PlantPoint& b = skeleton_.points[to];
        PlantPoint point;
        point.position = Lerp(a.position, b.position, along);
        point.radius = math::Lerp(fromRadius, b.radius, along);
        point.lengthFromRoot = math::Lerp(a.lengthFromRoot, b.lengthFromRoot, along);
        point.lengthFromSeed = math::Lerp(a.lengthFromSeed, b.lengthFromSeed, along);
        point.budNumber = skeleton_.nextBudNumber++;
        (void)skeleton_.points.TryPushBack(point);
        if (hasGrowth_) {
            const PlantBudGrowth bud = LerpGrowth(skeleton_.growth[from], skeleton_.growth[own],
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
