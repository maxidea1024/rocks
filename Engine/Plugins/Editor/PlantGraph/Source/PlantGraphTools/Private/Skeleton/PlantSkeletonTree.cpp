// 뼈대의 부모와 자식 관계, 규칙 검사(Docs/Design/Foliage 15.2절).
#include <Core/Containers/HashMap.h>
#include <Core/Math/MathUtility.h>
#include <PlantGraphTools/Skeleton/PlantSkeletonTree.h>

namespace rocks::plant {

namespace {

using NumberTable = HashMap<uint32, uint32>;
using FaultResult = Result<PlantSkeletonFault>;

bool IsLength(float value) noexcept {
    return math::IsFinite(value) && value >= 0.0f;
}

bool AreFinite(Span<const float> values) noexcept {
    for (const float value : values) {
        if (!math::IsFinite(value)) {
            return false;
        }
    }

    return true;
}

bool IsGoodGrowth(const PlantBudGrowth& bud) noexcept {
    const PlantBudDirections& ways = bud.directions;
    const float values[] = {
        bud.hormones.apical,  bud.hormones.axillary,   bud.hormones.axillaryInhibition,
        bud.hormones.radical, bud.hormones.ethylene,   bud.hormones.cytokinin,
        bud.light.available,  bud.light.resource,      bud.light.branch,
        bud.light.collision,  bud.meristem.multiplier, bud.meristem.inactive,
        bud.meristem.daVinci, bud.meristem.parentDot,  bud.meristem.degradation,
        bud.seedRadius,       bud.seedRadiusRatio};
    return ways.apical.IsFinite() && ways.axillary.IsFinite() && ways.lightOptimal.IsFinite() &&
           ways.lightSuboptimal.IsFinite() && ways.guide.IsFinite() && ways.up.IsFinite() &&
           AreFinite(Span<const float>(values));
}

// 점과 성장 자료의 값, 가지의 구간이다. 할당하지 않는다.
PlantSkeletonFault CheckRows(const PlantSkeleton& skeleton) noexcept {
    if (skeleton.points.Size() > PlantSkeletonTree::MaxPoints ||
        skeleton.branches.Size() > PlantSkeletonTree::MaxBranches) {
        return PlantSkeletonFault::TooLarge;
    }

    if (!skeleton.growth.IsEmpty() && !skeleton.HasGrowth()) {
        return PlantSkeletonFault::GrowthSize;
    }

    for (const PlantPoint& point : skeleton.points) {
        if (!point.position.IsFinite() || !IsLength(point.radius) ||
            !IsLength(point.lengthFromRoot) || !IsLength(point.lengthFromSeed)) {
            return PlantSkeletonFault::BadValue;
        }
    }

    for (const PlantBudGrowth& bud : skeleton.growth) {
        if (!IsGoodGrowth(bud)) {
            return PlantSkeletonFault::BadValue;
        }
    }

    usize next = 0;
    for (const PlantBranch& branch : skeleton.branches) {
        if (branch.firstPoint != next || branch.pointCount == 0 ||
            branch.pointCount > skeleton.branchPoints.Size() - next) {
            return PlantSkeletonFault::BadRange;
        }

        next += branch.pointCount;
    }

    if (next != skeleton.branchPoints.Size()) {
        return PlantSkeletonFault::BadRange;
    }

    for (const uint32 point : skeleton.branchPoints) {
        if (point >= skeleton.points.Size()) {
            return PlantSkeletonFault::BadRange;
        }
    }

    return PlantSkeletonFault::None;
}

// number를 index로 넣는다. 0이거나 next 이상이거나 이미 있으면 BadNumber다.
FaultResult AddNumber(NumberTable& table, uint32 number, uint32 next, usize index) noexcept {
    auto added = table.Insert(number, static_cast<uint32>(index));
    if (!added) {
        return FaultResult::Failure(added.Error());
    }

    return FaultResult::Success(number != 0 && number < next &&
                                        added.Value() == InsertOutcome::Inserted
                                    ? PlantSkeletonFault::None
                                    : PlantSkeletonFault::BadNumber);
}

FaultResult CheckBudNumbers(const PlantSkeleton& skeleton, Allocator& allocator) noexcept {
    NumberTable buds(allocator);
    if (auto reserved = buds.Reserve(skeleton.points.Size()); !reserved) {
        return FaultResult::Failure(reserved.Error());
    }

    for (usize index = 0; index < skeleton.points.Size(); ++index) {
        auto added =
            AddNumber(buds, skeleton.points[index].budNumber, skeleton.nextBudNumber, index);
        if (!added || added.Value() != PlantSkeletonFault::None) {
            return added;
        }
    }

    return FaultResult::Success(PlantSkeletonFault::None);
}

} // namespace

PlantSkeletonTree::PlantSkeletonTree(Allocator& allocator) noexcept
    : links_(allocator), children_(allocator), order_(allocator) {
}

usize PlantSkeletonTree::ByteSize() const noexcept {
    return links_.Capacity() * sizeof(Link) +
           (children_.Capacity() + order_.Capacity()) * sizeof(uint32);
}

void PlantSkeletonTree::Clear() noexcept {
    links_.Clear();
    children_.Clear();
    order_.Clear();
}

Result<void> PlantSkeletonTree::Build(const PlantSkeleton& skeleton,
                                      PlantSkeletonFault& fault) noexcept {
    Clear();
    fault = CheckRows(skeleton);
    auto found = FaultResult::Success(fault);
    if (fault == PlantSkeletonFault::None) {
        found = CheckBudNumbers(skeleton, links_.GetAllocator());
    }

    if (found && found.Value() == PlantSkeletonFault::None) {
        found = BuildLinks(skeleton);
    }

    if (found && found.Value() == PlantSkeletonFault::None) {
        found = CheckSharing(skeleton);
    }

    if (found && found.Value() == PlantSkeletonFault::None) {
        auto sorted = SortChildren();
        found = sorted ? BuildOrder(skeleton) : FaultResult::Failure(sorted.Error());
    }

    if (!found) {
        Clear();
        fault = PlantSkeletonFault::None;
        return Result<void>::Failure(found.Error());
    }

    fault = found.Value();
    if (fault != PlantSkeletonFault::None) {
        Clear();
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

FaultResult PlantSkeletonTree::BuildLinks(const PlantSkeleton& skeleton) noexcept {
    const usize count = skeleton.branches.Size();
    NumberTable numbers(links_.GetAllocator());
    NumberTable trunks(links_.GetAllocator());
    if (auto reserved = numbers.Reserve(count); !reserved) {
        return FaultResult::Failure(reserved.Error());
    }

    if (auto sized = links_.TryResize(count); !sized) {
        return FaultResult::Failure(sized.Error());
    }

    for (usize index = 0; index < count; ++index) {
        auto added =
            AddNumber(numbers, skeleton.branches[index].number, skeleton.nextBranchNumber, index);
        if (!added || added.Value() != PlantSkeletonFault::None) {
            return added;
        }
    }

    for (usize index = 0; index < count; ++index) {
        const PlantBranch& branch = skeleton.branches[index];
        if (branch.IsTrunk()) {
            auto added = trunks.Insert(branch.plantNumber, static_cast<uint32>(index));
            if (!added) {
                return FaultResult::Failure(added.Error());
            }

            if (added.Value() != InsertOutcome::Inserted || branch.generation != 1) {
                return FaultResult::Success(PlantSkeletonFault::BadPlant);
            }

            continue;
        }

        const uint32* parent = numbers.Find(branch.parentNumber);
        if (parent == nullptr) {
            return FaultResult::Success(PlantSkeletonFault::BadParent);
        }

        const PlantBranch& above = skeleton.branches[*parent];
        if (above.plantNumber != branch.plantNumber || above.generation >= branch.generation) {
            return FaultResult::Success(PlantSkeletonFault::BadPlant);
        }

        links_[index].parent = *parent;
    }

    return FaultResult::Success(PlantSkeletonFault::None);
}

FaultResult PlantSkeletonTree::CheckSharing(const PlantSkeleton& skeleton) noexcept {
    // 점마다 그 점을 자기 것으로 갖는 가지와 그 안의 차례다.
    struct Place {
        uint32 branch = NoBranch;
        uint32 position = 0;
    };

    Array<Place> places(links_.GetAllocator());
    if (auto sized = places.TryResize(skeleton.points.Size()); !sized) {
        return FaultResult::Failure(sized.Error());
    }

    for (usize index = 0; index < skeleton.branches.Size(); ++index) {
        const PlantBranch& branch = skeleton.branches[index];
        const Span<const uint32> points = skeleton.PointsOf(branch);
        for (usize at = branch.IsTrunk() ? 0 : 1; at < points.Size(); ++at) {
            Place& place = places[points[at]];
            if (place.branch != NoBranch) {
                return FaultResult::Success(PlantSkeletonFault::BadSharing);
            }

            place = {static_cast<uint32>(index), static_cast<uint32>(at)};
        }
    }

    for (usize index = 0; index < skeleton.branches.Size(); ++index) {
        Link& link = links_[index];
        if (link.parent == NoBranch) {
            continue;
        }

        const uint32 first = skeleton.PointsOf(skeleton.branches[index])[0];
        // 부모의 첫 점은 부모의 부모와 나눠 쓰는 점일 수 있다.
        if (first == skeleton.PointsOf(skeleton.branches[link.parent])[0]) {
            continue;
        }

        if (places[first].branch != link.parent) {
            return FaultResult::Success(PlantSkeletonFault::BadSharing);
        }

        link.attach = places[first].position;
    }

    for (const Place& place : places) {
        if (place.branch == NoBranch) {
            return FaultResult::Success(PlantSkeletonFault::LoosePoint);
        }
    }

    return FaultResult::Success(PlantSkeletonFault::None);
}

Result<void> PlantSkeletonTree::SortChildren() noexcept {
    if (auto reserved = children_.TryReserve(links_.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < links_.Size(); ++index) {
        if (links_[index].parent != NoBranch) {
            if (auto added = children_.TryPushBack(static_cast<uint32>(index)); !added) {
                return added;
            }
        }
    }

    children_.Sort([this](uint32 left, uint32 right) noexcept {
        const Link& a = links_[left];
        const Link& b = links_[right];
        if (a.parent != b.parent) {
            return a.parent < b.parent;
        }

        return a.attach != b.attach ? a.attach < b.attach : left < right;
    });
    for (usize at = 0; at < children_.Size(); ++at) {
        Link& parent = links_[links_[children_[at]].parent];
        if (parent.childCount == 0) {
            parent.firstChild = static_cast<uint32>(at);
        }

        ++parent.childCount;
    }

    return Result<void>::Success();
}

FaultResult PlantSkeletonTree::BuildOrder(const PlantSkeleton& skeleton) noexcept {
    Array<uint32> waiting(links_.GetAllocator());
    const usize count = skeleton.branches.Size();
    auto reserved = order_.TryReserve(count);
    if (reserved) {
        reserved = waiting.TryReserve(count);
    }

    if (!reserved) {
        return FaultResult::Failure(reserved.Error());
    }

    for (usize index = count; index > 0; --index) {
        if (links_[index - 1].parent == NoBranch) {
            (void)waiting.TryPushBack(static_cast<uint32>(index - 1));
        }
    }

    while (!waiting.IsEmpty()) {
        const uint32 branch = waiting.TryPopBack().Value();
        (void)order_.TryPushBack(branch);
        // 나중에 넣은 것이 먼저 나온다. 끝에 붙은 자식이 먼저이고, 같은 점이면 앞선 것이 먼저다.
        const Span<const uint32> children = Children(branch);
        for (usize first = 0; first < children.Size();) {
            usize end = first + 1;
            while (end < children.Size() &&
                   links_[children[end]].attach == links_[children[first]].attach) {
                ++end;
            }

            for (usize at = end; at > first; --at) {
                (void)waiting.TryPushBack(children[at - 1]);
            }

            first = end;
        }
    }

    // 세대가 부모보다 커야 하므로 돌아오는 부모는 이미 걸렀다.
    return FaultResult::Success(order_.Size() == count ? PlantSkeletonFault::None
                                                       : PlantSkeletonFault::BadParent);
}

} // namespace rocks::plant
