// 작은 나무 옮겨 적기(Docs/Design/Foliage 17.18절).
#include "PlantGraftJoining.h"

#include "../Body/PlantBodyWork.h"
#include "../Growth/PlantRandom.h"

#include <Base/NumericLimits.h>
#include <Core/Containers/HashSet.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>

namespace rocks::plant {

namespace {

constexpr uint32 NoGraft = NumericLimits<uint32>::Max();

class PlantGraftJoiner {
public:
    PlantGraftJoiner(const PlantGraftStock& stock, Span<const PlantGraft> grafts,
                     const PlantSkeletonTree& tree, Span<const float> baseRadii, float radiusMatch,
                     PlantSkeleton& host, const CancelToken& cancel) noexcept
        : stock_(stock), grafts_(grafts), tree_(tree), baseRadii_(baseRadii),
          radiusMatch_(radiusMatch), host_(host), cancel_(cancel), hasGrowth_(host.HasGrowth()),
          hostBranchCount_(host.branches.Size()), places_(host.points.GetAllocator()),
          continuing_(host.points.GetAllocator()), usedKeys_(host.points.GetAllocator()) {
    }

    Result<void> Run() noexcept {
        auto done = Prepare();
        if (done) {
            done = PlaceGrafts();
        }

        // 나무의 성장 자료는 붙은 나무를 옮겨 적은 뒤에 고친다. 옮길 때 붙는 점의 값을 읽는다.
        for (usize at = 0; done && at < grafts_.Size(); ++at) {
            if (cancel_.IsCancellationRequested()) {
                return Result<void>::Failure(ErrorCode::Cancelled);
            }

            AddPoints(grafts_[at], places_[at]);
        }

        if (done) {
            done = BuildBranches();
        }

        if (done && hasGrowth_) {
            WakeAttachPoints();
            done = AgePlants();
        }

        if (done && hasGrowth_) {
            done = AddDaVinci();
        }

        return done;
    }

private:
    // 붙은 나무 하나가 놓인 곳이다.
    struct Place {
        // 그 나무의 첫 새 점과 첫 새 가지의 번호다. 끝에 이었으면 줄기의 번호는 쓰지 않는다.
        uint32 firstPoint = 0;
        uint32 firstBranchNumber = 0;
        float radiusFactor = 1.0f;
        bool isContinuing = false;
        // 작은 나무의 키를 이것과 섞는다.
        uint64 key = 0;
    };

    const PlantGraftStock::Plant& PlantOf(const PlantGraft& graft) const noexcept {
        return stock_.Plants()[graft.plant];
    }

    // 가지를 이을 나무를 정하고 메모리를 잡는다.
    Result<void> Prepare() noexcept {
        auto sized = continuing_.TryResize(hostBranchCount_);
        if (sized) {
            sized = places_.TryResize(grafts_.Size());
        }

        if (!sized) {
            return sized;
        }

        for (uint32& graft : continuing_) {
            graft = NoGraft;
        }

        uint64 points = host_.points.Size();
        uint64 branches = host_.branches.Size();
        for (usize at = 0; at < grafts_.Size(); ++at) {
            const PlantGraft& graft = grafts_[at];
            places_[at].firstPoint = static_cast<uint32>(points);
            points += PlantOf(graft).pointCount;
            branches += PlantOf(graft).branchCount;
            if (graft.isAtEnd && continuing_[graft.branch] == NoGraft) {
                continuing_[graft.branch] = static_cast<uint32>(at);
                places_[at].isContinuing = true;
                --branches;
            }

            if (points > PlantSkeletonTree::MaxPoints ||
                branches > PlantSkeletonTree::MaxBranches ||
                points - host_.points.Size() > NumericLimits<uint32>::Max() - host_.nextBudNumber ||
                branches - host_.branches.Size() >
                    NumericLimits<uint32>::Max() - host_.nextBranchNumber) {
                return Result<void>::Failure(ErrorCode::CapacityExceeded);
            }
        }

        auto reserved = host_.points.TryReserve(static_cast<usize>(points));
        if (reserved && hasGrowth_) {
            reserved = host_.growth.TryReserve(static_cast<usize>(points));
        }

        if (reserved) {
            reserved = host_.branches.TryReserve(static_cast<usize>(branches));
        }

        return reserved;
    }

    Result<void> PlaceGrafts() noexcept {
        for (usize branch = 0; branch < hostBranchCount_; ++branch) {
            if (continuing_[branch] != NoGraft) {
                ThickenBranch(static_cast<uint32>(branch));
            }
        }

        for (const PlantBudGrowth& bud : host_.growth) {
            if (auto added = usedKeys_.Add(uint64{bud.key}); !added) {
                return Result<void>::Failure(added.Error());
            }
        }

        for (const PlantBranch& branch : host_.branches) {
            if (auto added = usedKeys_.Add(uint64{branch.key}); !added) {
                return Result<void>::Failure(added.Error());
            }
        }

        // 점마다 지금까지 붙은 나무의 수다.
        Array<uint32> counts(host_.points.GetAllocator());
        if (auto sized = counts.TryResize(host_.points.Size()); !sized) {
            return sized;
        }

        for (usize at = 0; at < grafts_.Size(); ++at) {
            const PlantGraft& graft = grafts_[at];
            const PlantGraftStock::Plant& plant = PlantOf(graft);
            Place& place = places_[at];
            // 끝에 이으면 줄기의 몫인 첫 번호가 남지 않게 하나 앞에서 시작한다.
            const uint32 skipped = place.isContinuing ? 1 : 0;
            place.firstBranchNumber = host_.nextBranchNumber - skipped;
            host_.nextBranchNumber += plant.branchCount - skipped;
            place.radiusFactor = RadiusFactor(graft, place.isContinuing);
            place.key = MakeKey(graft, counts[graft.point]);
        }

        return Result<void>::Success();
    }

    // 끝에 이을 가지를, 길어진 만큼 덜 가늘어지게 한다.
    void ThickenBranch(uint32 index) noexcept {
        const PlantGraft& graft = grafts_[continuing_[index]];
        const PlantGraftStock::Plant& plant = PlantOf(graft);
        const PlantBranch& branch = host_.branches[index];
        const Span<const uint32> points = host_.PointsOf(branch);
        float& tip = host_.points[graft.point].radius;
        const float root = baseRadii_[index];
        const float end = tip;
        float length = 0.0f;
        for (usize at = 1; at < points.Size(); ++at) {
            length +=
                Distance(host_.points[points[at - 1]].position, host_.points[points[at]].position);
        }

        const float whole = length + plant.length * graft.scale;
        if (end < root && whole > 0.0f) {
            const float newEnd = math::Lerp(root, end, length / whole);
            for (usize at = FirstOwnPoint(branch); at < points.Size(); ++at) {
                float& radius = host_.points[points[at]].radius;
                radius = math::Lerp(newEnd, root, (radius - end) / (root - end));
            }
        }

        if (tip <= 0.0f) {
            tip = stock_.SkeletonOf(plant).points[plant.root].radius * graft.scale;
        }
    }

    float RadiusFactor(const PlantGraft& graft, bool isContinuing) const noexcept {
        const PlantGraftStock::Plant& plant = PlantOf(graft);
        const float own = stock_.SkeletonOf(plant).points[plant.root].radius;
        const float wanted = host_.points[graft.point].radius;
        if (own <= 0.0f || wanted <= 0.0f) {
            return graft.scale;
        }

        return math::Lerp(graft.scale, wanted / own, isContinuing ? 1.0f : radiusMatch_);
    }

    // count는 그 점에 붙은 나무의 수다. 앞 노드에서 붙은 것과 키가 겹치면 다음 차례를 쓴다.
    uint64 MakeKey(const PlantGraft& graft, uint32& count) const noexcept {
        const uint64 grown = hasGrowth_ ? host_.growth[graft.point].key : 0;
        const uint64 attach = grown != 0 ? grown : host_.points[graft.point].budNumber;
        uint64 key = PlantLineageKey(attach, PlantRandomUse::GraftKey, count++);
        while (hasGrowth_ && IsUsed(PlantOf(graft), key)) {
            key = PlantLineageKey(attach, PlantRandomUse::GraftKey, count++);
        }

        return key;
    }

    // 앞 노드에서 붙은 것과 일부만 같은 나무일 수 있어 키를 모두 본다.
    bool IsUsed(const PlantGraftStock::Plant& plant, uint64 graft) const noexcept {
        const PlantSkeleton& source = stock_.SkeletonOf(plant);
        const auto isUsed = [&](uint64 own) noexcept {
            return own != 0 && usedKeys_.Contains(KeyIn(graft, own));
        };
        for (const uint32 point : stock_.PointsOf(plant)) {
            if (isUsed(source.growth[point].key)) {
                return true;
            }
        }

        for (const uint32 branch : stock_.BranchesOf(plant)) {
            if (isUsed(source.branches[branch].key)) {
                return true;
            }
        }

        return false;
    }

    static uint64 KeyIn(uint64 graft, uint64 own) noexcept {
        return own != 0 ? PlantLineageKey(graft ^ own, PlantRandomUse::GraftKey) : 0;
    }

    void AddPoints(const PlantGraft& graft, const Place& place) noexcept {
        const PlantGraftStock::Plant& plant = PlantOf(graft);
        const PlantSkeleton& source = stock_.SkeletonOf(plant);
        const PlantPoint root = source.points[plant.root];
        const PlantPoint attach = host_.points[graft.point];
        for (const uint32 index : stock_.PointsOf(plant)) {
            PlantPoint point = source.points[index];
            point.position =
                attach.position +
                graft.rotation.RotateVector(point.position - root.position) * graft.scale;
            point.radius *= place.radiusFactor;
            const auto lengthen = [&](float length, float from, float to) noexcept {
                return math::Max(length - from, 0.0f) * graft.scale + to;
            };
            point.lengthFromRoot =
                lengthen(point.lengthFromRoot, root.lengthFromRoot, attach.lengthFromRoot);
            point.lengthFromSeed =
                lengthen(point.lengthFromSeed, root.lengthFromSeed, attach.lengthFromSeed);
            point.budNumber = host_.nextBudNumber++;
            (void)host_.points.TryPushBack(point);
            if (hasGrowth_) {
                (void)host_.growth.TryPushBack(MoveGrowth(source.growth[index], graft, place));
            }
        }

        if (hasGrowth_) {
            FitToAttachPoint(graft, place);
        }
    }

    PlantBudGrowth MoveGrowth(PlantBudGrowth bud, const PlantGraft& graft,
                              const Place& place) const noexcept {
        PlantBudDirections& ways = bud.directions;
        ways.apical = graft.rotation.RotateVector(ways.apical);
        ways.axillary = graft.rotation.RotateVector(ways.axillary);
        ways.guide = graft.rotation.RotateVector(ways.guide);
        ways.up = graft.rotation.RotateVector(ways.up);
        bud.development.generation += static_cast<int32>(AddedGenerations(graft, place));
        bud.development.ageSenescence = 0;
        bud.development.lightSenescence = 0;
        bud.seedRadius *= place.radiusFactor;
        bud.key = KeyIn(place.key, bud.key);
        return bud;
    }

    // 작은 나무의 줄기는 1세대다. 끝에 이으면 그 가지의 세대가 된다.
    uint32 AddedGenerations(const PlantGraft& graft, const Place& place) const noexcept {
        return host_.branches[graft.branch].generation - (place.isContinuing ? 1 : 0);
    }

    // 이은 줄기의 가지 나이와, 붙는 점에서 나는 가지가 벌어진 각을 정한다.
    void FitToAttachPoint(const PlantGraft& graft, const Place& place) noexcept {
        const PlantGraftStock::Plant& plant = PlantOf(graft);
        const PlantSkeleton& source = stock_.SkeletonOf(plant);
        const PlantBudGrowth& attach = host_.growth[graft.point];
        for (const uint32 index : stock_.BranchesOf(plant)) {
            const Span<const uint32> points = source.PointsOf(source.branches[index]);
            const bool isContinued = place.isContinuing && index == plant.trunk;
            for (usize at = 1; isContinued && at < points.Size(); ++at) {
                GrowthAt(plant, place, points[at]).development.branchAge =
                    attach.development.branchAge;
            }

            if (!isContinued && points[0] == plant.root && points.Size() > 1) {
                PlantBudGrowth& bud = GrowthAt(plant, place, points[1]);
                bud.meristem.parentDot = Dot(bud.directions.apical, attach.directions.apical);
            }
        }
    }

    PlantBudGrowth& GrowthAt(const PlantGraftStock::Plant& plant, const Place& place,
                             uint32 point) noexcept {
        return host_.growth[place.firstPoint + stock_.RankOfPoint(plant, point)];
    }

    Result<void> BuildBranches() noexcept {
        Array<uint32> branchPoints(host_.points.GetAllocator());
        for (usize index = 0; index < hostBranchCount_; ++index) {
            PlantBranch& branch = host_.branches[index];
            const usize first = branchPoints.Size();
            auto added = branchPoints.TryAppend(host_.PointsOf(branch));
            if (added && continuing_[index] != NoGraft) {
                const PlantGraft& graft = grafts_[continuing_[index]];
                added = AddBranchPoints(graft, places_[continuing_[index]], PlantOf(graft).trunk, 1,
                                        branchPoints);
            }

            if (!added) {
                return added;
            }

            branch.firstPoint = static_cast<uint32>(first);
            branch.pointCount = static_cast<uint32>(branchPoints.Size() - first);
        }

        for (usize at = 0; at < grafts_.Size(); ++at) {
            if (auto added = AddBranches(grafts_[at], places_[at], branchPoints); !added) {
                return added;
            }
        }

        host_.branchPoints = Move(branchPoints);
        return Result<void>::Success();
    }

    Result<void> AddBranches(const PlantGraft& graft, const Place& place,
                             Array<uint32>& branchPoints) noexcept {
        const PlantGraftStock::Plant& plant = PlantOf(graft);
        const PlantSkeleton& source = stock_.SkeletonOf(plant);
        const Span<const uint32> indices = stock_.BranchesOf(plant);
        const uint32 hostNumber = host_.branches[graft.branch].number;
        for (usize rank = place.isContinuing ? 1 : 0; rank < indices.Size(); ++rank) {
            PlantBranch branch = source.branches[indices[rank]];
            const usize first = branchPoints.Size();
            if (auto added = AddBranchPoints(graft, place, indices[rank], 0, branchPoints);
                !added) {
                return added;
            }

            branch.firstPoint = static_cast<uint32>(first);
            branch.pointCount = static_cast<uint32>(branchPoints.Size() - first);
            branch.number = place.firstBranchNumber + static_cast<uint32>(rank);
            // 맨 앞이 줄기다.
            const uint32 parent =
                rank == 0 ? 0 : stock_.RankOfBranch(plant, stock_.ParentOf(plant, indices[rank]));
            const bool isOnHost = rank == 0 || (parent == 0 && place.isContinuing);
            branch.parentNumber = isOnHost ? hostNumber : place.firstBranchNumber + parent;
            branch.plantNumber = host_.branches[graft.branch].plantNumber;
            branch.generation += AddedGenerations(graft, place);
            branch.plantAge = 0;
            branch.key = KeyIn(place.key, branch.key);
            if (auto added = host_.branches.TryPushBack(branch); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    // 작은 나무의 가지 하나의 점들을 skipped번째부터 더한다.
    Result<void> AddBranchPoints(const PlantGraft& graft, const Place& place, uint32 index,
                                 usize skipped, Array<uint32>& out) const noexcept {
        const PlantGraftStock::Plant& plant = PlantOf(graft);
        const PlantSkeleton& source = stock_.SkeletonOf(plant);
        const Span<const uint32> points = source.PointsOf(source.branches[index]);
        for (usize at = skipped; at < points.Size(); ++at) {
            const uint32 rank = stock_.RankOfPoint(plant, points[at]);
            const uint32 point =
                rank == PlantGraftStock::AtRoot ? graft.point : place.firstPoint + rank;
            if (auto added = out.TryPushBack(uint32{point}); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    void WakeAttachPoints() noexcept {
        for (usize at = 0; at < grafts_.Size(); ++at) {
            PlantBudStatus& status = host_.growth[grafts_[at].point].status;
            status.isTriggered = true;
            status.isDormant = false;
            ++status.numTriggered;
            if (places_[at].isContinuing) {
                status.isApicalMeristem = false;
                status.isBrokenTip = false;
            }
        }
    }

    // 붙은 나무가 자란 해의 수만큼 그 식물이 나이를 먹는다.
    Result<void> AgePlants() noexcept {
        Array<int32> years(host_.points.GetAllocator());
        if (auto sized = years.TryResize(hostBranchCount_); !sized) {
            return sized;
        }

        for (const PlantGraft& graft : grafts_) {
            years[graft.branch] = math::Max(years[graft.branch], PlantOf(graft).years);
        }

        // 부모가 늘 앞이고 식물 하나는 이어져 있다.
        const Span<const uint32> order = tree_.Order();
        for (usize at = order.Size(); at-- > 0;) {
            if (const uint32 parent = tree_.Parent(order[at]);
                parent != PlantSkeletonTree::NoBranch) {
                years[parent] = math::Max(years[parent], years[order[at]]);
            }
        }

        const uint32 firstNew =
            grafts_.IsEmpty() ? static_cast<uint32>(host_.points.Size()) : places_[0].firstPoint;
        int32 added = 0;
        for (const uint32 index : order) {
            PlantBranch& branch = host_.branches[index];
            if (branch.IsTrunk()) {
                added = math::Max(years[index], 0);
                branch.plantAge += static_cast<uint32>(added);
            }

            const Span<const uint32> points = host_.PointsOf(branch);
            for (usize own = FirstOwnPoint(branch); own < points.Size(); ++own) {
                if (points[own] < firstNew) {
                    host_.growth[points[own]].development.budAge += added;
                }
            }
        }

        return Result<void>::Success();
    }

    // 붙은 나무의 daVinci를 붙는 점과 그 뿌리 쪽 모두에 더한다.
    Result<void> AddDaVinci() noexcept {
        Array<float> added(host_.points.GetAllocator());
        if (auto sized = added.TryResize(host_.points.Size()); !sized) {
            return sized;
        }

        for (const PlantGraft& graft : grafts_) {
            added[graft.point] += PlantOf(graft).daVinci;
        }

        const Span<const uint32> order = tree_.Order();
        for (usize at = order.Size(); at-- > 0;) {
            const PlantBranch& branch = host_.branches[order[at]];
            const Span<const uint32> points = host_.PointsOf(branch);
            float sum = 0.0f;
            for (usize own = points.Size(); own-- > FirstOwnPoint(branch);) {
                sum += added[points[own]];
                host_.growth[points[own]].meristem.daVinci += sum;
            }

            if (!branch.IsTrunk()) {
                added[points[0]] += sum;
            }
        }

        return Result<void>::Success();
    }

    const PlantGraftStock& stock_;
    Span<const PlantGraft> grafts_;
    const PlantSkeletonTree& tree_;
    Span<const float> baseRadii_;
    const float radiusMatch_;
    PlantSkeleton& host_;
    const CancelToken& cancel_;
    const bool hasGrowth_;
    const usize hostBranchCount_;
    // grafts_와 같은 차례다.
    Array<Place> places_;
    // 가지마다 그 끝을 잇는 나무의 차례다. 없으면 NoGraft다.
    Array<uint32> continuing_;
    HashSet<uint64> usedKeys_;
};

} // namespace

Result<void> JoinPlantGrafts(const PlantGraftStock& stock, Span<const PlantGraft> grafts,
                             const PlantSkeletonTree& tree, Span<const float> baseRadii,
                             float radiusMatch, PlantSkeleton& host,
                             const CancelToken& cancel) noexcept {
    return PlantGraftJoiner(stock, grafts, tree, baseRadii, radiusMatch, host, cancel).Run();
}

} // namespace rocks::plant
