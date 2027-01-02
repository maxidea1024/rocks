// 작은 나무가 붙는 점(Docs/Design/Foliage 17.18절).
#include "PlantGraftAttaching.h"

#include "../Body/PlantBodyWork.h"
#include "../Body/PlantPointMixing.h"
#include "../Growth/PlantRandom.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <PlantGraphTools/Skeleton/PlantSkeletonTree.h>

namespace rocks::plant {

namespace {

// 마디에서 이보다 가까운 둘은 한 점이다(마디 길이의 비율).
constexpr float SamePointFraction = 0.01f;

class PlantGraftAttacher {
public:
    PlantGraftAttacher(Span<const float> baseRadii, Span<PlantGraft> grafts,
                       PlantSkeleton& host) noexcept
        : baseRadii_(baseRadii), grafts_(grafts), host_(host), hasGrowth_(host.HasGrowth()),
          branchPoints_(host.points.GetAllocator()), order_(host.points.GetAllocator()) {
    }

    Result<void> Run() noexcept {
        if (host_.points.Size() + grafts_.Size() > PlantSkeletonTree::MaxPoints ||
            grafts_.Size() > NumericLimits<uint32>::Max() - host_.nextBudNumber) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        // 넣는 점은 붙일 나무보다 많지 않다.
        auto ready = host_.points.TryReserve(host_.points.Size() + grafts_.Size());
        if (ready && hasGrowth_) {
            ready = host_.growth.TryReserve(host_.growth.Size() + grafts_.Size());
        }

        if (ready) {
            ready = branchPoints_.TryReserve(host_.branchPoints.Size() + grafts_.Size());
        }

        if (ready) {
            ready = SortGrafts();
        }

        if (!ready) {
            return ready;
        }

        for (usize branch = 0; branch < host_.branches.Size(); ++branch) {
            AttachToBranch(static_cast<uint32>(branch));
        }

        host_.branchPoints = Move(branchPoints_);
        return Result<void>::Success();
    }

private:
    // 가지를 따라가는 차례로 늘어놓는다.
    Result<void> SortGrafts() noexcept {
        if (auto sized = order_.TryResize(grafts_.Size()); !sized) {
            return sized;
        }

        for (usize at = 0; at < order_.Size(); ++at) {
            order_[at] = static_cast<uint32>(at);
        }

        order_.Sort([this](uint32 left, uint32 right) noexcept {
            const PlantGraft& a = grafts_[left];
            const PlantGraft& b = grafts_[right];
            if (a.branch != b.branch) {
                return a.branch < b.branch;
            }

            if (a.segment != b.segment) {
                return a.segment < b.segment;
            }

            return a.fraction != b.fraction ? a.fraction < b.fraction : left < right;
        });
        return Result<void>::Success();
    }

    void AttachToBranch(uint32 index) noexcept {
        PlantBranch& branch = host_.branches[index];
        const Span<const uint32> points = host_.PointsOf(branch);
        const usize first = branchPoints_.Size();
        (void)branchPoints_.TryPushBack(uint32{points[0]});
        for (usize segment = 0; segment + 1 < points.Size(); ++segment) {
            AttachToSegment(index, segment, points);
            (void)branchPoints_.TryPushBack(uint32{points[segment + 1]});
        }

        branch.firstPoint = static_cast<uint32>(first);
        branch.pointCount = static_cast<uint32>(branchPoints_.Size() - first);
    }

    void AttachToSegment(uint32 branch, usize segment, Span<const uint32> points) noexcept {
        const uint32 from = points[segment];
        const uint32 to = points[segment + 1];
        // 줄기가 아닌 가지의 첫 점은 부모의 것이라 거기에 붙이지 않는다.
        const bool isFromParent = segment < FirstOwnPoint(host_.branches[branch]);
        uint32 added = 0;
        float last = 0.0f;
        for (; next_ < order_.Size(); ++next_) {
            PlantGraft& graft = grafts_[order_[next_]];
            if (graft.branch != branch || graft.segment != segment) {
                return;
            }

            const float along =
                isFromParent ? math::Max(graft.fraction, SamePointFraction) : graft.fraction;
            if (along >= 1.0f - SamePointFraction) {
                graft.point = to;
                graft.isAtEnd = segment + 2 == points.Size();
            } else if (!isFromParent && along <= SamePointFraction) {
                graft.point = from;
            } else if (added > 0 && along - last <= SamePointFraction) {
                graft.point = static_cast<uint32>(host_.points.Size() - 1);
            } else {
                const float radius =
                    segment == 0 ? baseRadii_[branch] : float{host_.points[from].radius};
                AddPoint(from, to, radius, isFromParent, along, added);
                graft.point = static_cast<uint32>(host_.points.Size() - 1);
                (void)branchPoints_.TryPushBack(uint32{graft.point});
                last = along;
                ++added;
            }
        }
    }

    void AddPoint(uint32 from, uint32 to, float fromRadius, bool isFromParent, float along,
                  uint32 order) noexcept {
        PlantPoint point = MixPlantPoints(host_.points[from], fromRadius, host_.points[to], along);
        point.budNumber = host_.nextBudNumber++;
        (void)host_.points.TryPushBack(point);
        if (!hasGrowth_) {
            return;
        }

        const PlantBudGrowth& before = host_.growth[from];
        const PlantBudGrowth& after = host_.growth[to];
        PlantBudGrowth bud = MixPlantGrowth(before, isFromParent ? after : before, after, along);
        if (isFromParent) {
            bud.meristem.daVinci = after.meristem.daVinci;
            bud.meristem.parentDot = after.meristem.parentDot;
            bud.meristem.degradation = after.meristem.degradation;
        }

        const uint64 lineage = PlantLineageKey(before.key, PlantRandomUse::PointKey, order);
        bud.key = PlantLineageKey(lineage ^ after.key, PlantRandomUse::PointKey);
        (void)host_.growth.TryPushBack(bud);
    }

    Span<const float> baseRadii_;
    Span<PlantGraft> grafts_;
    PlantSkeleton& host_;
    const bool hasGrowth_;
    Array<uint32> branchPoints_;
    // 가지를 따라가는 차례의 grafts_ 색인과, 아직 붙는 점을 정하지 않은 첫 자리다.
    Array<uint32> order_;
    usize next_ = 0;
};

} // namespace

Result<void> AttachPlantGrafts(Span<const float> baseRadii, Span<PlantGraft> grafts,
                               PlantSkeleton& host) noexcept {
    return PlantGraftAttacher(baseRadii, grafts, host).Run();
}

} // namespace rocks::plant
