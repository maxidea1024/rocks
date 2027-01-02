// 자라는 식물의 상태(Docs/Design/Foliage 16.2절).
#include "PlantGrowthState.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/VectorUtility.h>
#include <Core/Move.h>

namespace rocks::plant {

namespace {

// 이보다 짧은 벡터는 방향이 없는 것으로 본다.
constexpr float ShortestAxis = 1.0e-5f;

} // namespace

Quat TurnAbout(const Vec3& axis, float radians) noexcept {
    const Vec3 unit = axis.NormalizedOr(Vec3(), ShortestAxis);
    if (unit.LengthSquared() == 0.0f) {
        return Quat::Identity();
    }

    auto turn = Quat::TryFromAxisAngle(unit, radians);
    return turn ? turn.Value() : Quat::Identity();
}

Quat TurnBetween(const Vec3& from, const Vec3& to) noexcept {
    const Vec3 start = from.NormalizedOr(Vec3(), ShortestAxis);
    const Vec3 end = to.NormalizedOr(Vec3(), ShortestAxis);
    const bool hasBoth = start.LengthSquared() > 0.0f && end.LengthSquared() > 0.0f;
    return hasBoth ? math::FindBetweenNormals(start, end) : Quat::Identity();
}

float YearlyThickening(const PlantGrowthSettings& settings, const PlantBudGrowth& bud) noexcept {
    return settings.yearlyRadius *
           math::Lerp(1.0f, bud.seedRadiusRatio, settings.seedRadiusEffect) *
           bud.meristem.multiplier;
}

PlantGrowthState::PlantGrowthState(Allocator& allocator) noexcept
    : buds(allocator), branches(allocator) {
}

Result<void> PlantGrowthState::Load(const PlantSkeleton& skeleton) noexcept {
    buds.Clear();
    branches.Clear();
    if (!skeleton.HasGrowth()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = buds.GetAllocator();
    PlantSkeletonTree tree(allocator);
    PlantSkeletonFault fault = PlantSkeletonFault::None;
    if (auto built = tree.Build(skeleton, fault); !built) {
        return built;
    }

    Array<uint32> branchOrder(allocator);
    Array<uint32> pointOrder(allocator);
    if (auto ordered = OrderRows(skeleton, tree, branchOrder, pointOrder); !ordered) {
        return ordered;
    }

    nextBudNumber_ = skeleton.nextBudNumber;
    nextBranchNumber_ = skeleton.nextBranchNumber;
    return LoadRows(skeleton, tree, branchOrder.View(), pointOrder.View());
}

Result<void> PlantGrowthState::OrderRows(const PlantSkeleton& skeleton,
                                         const PlantSkeletonTree& tree, Array<uint32>& branchOrder,
                                         Array<uint32>& pointOrder) const noexcept {
    auto sized = branchOrder.TryResize(skeleton.branches.Size());
    if (sized) {
        sized = pointOrder.TryResize(skeleton.points.Size());
    }

    if (!sized) {
        return sized;
    }

    // 성장이 만든 뼈대는 이미 뿌리 쪽이 앞이다. 그 차례를 지켜야 나눠 키운 것과 한 번에 키운 것의
    // 합이 비트까지 같다.
    bool isRootFirst = true;
    for (uint32 branch = 0; branch < skeleton.branches.Size(); ++branch) {
        branchOrder[branch] = branch;
        isRootFirst &= skeleton.branches[branch].IsTrunk() || tree.Parent(branch) < branch;
        const Span<const uint32> points = skeleton.PointsOf(skeleton.branches[branch]);
        for (usize at = 1; at < points.Size(); ++at) {
            isRootFirst &= points[at - 1] < points[at];
        }
    }

    for (uint32 point = 0; point < skeleton.points.Size(); ++point) {
        pointOrder[point] = point;
    }

    if (isRootFirst) {
        return Result<void>::Success();
    }

    usize branchCount = 0;
    usize pointCount = 0;
    for (const uint32 branch : tree.Order()) {
        branchOrder[branchCount++] = branch;
        const Span<const uint32> points = skeleton.PointsOf(skeleton.branches[branch]);
        for (usize at = skeleton.branches[branch].IsTrunk() ? 0 : 1; at < points.Size(); ++at) {
            pointOrder[pointCount++] = points[at];
        }
    }

    return Result<void>::Success();
}

Result<void> PlantGrowthState::LoadRows(const PlantSkeleton& skeleton,
                                        const PlantSkeletonTree& tree,
                                        Span<const uint32> branchOrder,
                                        Span<const uint32> pointOrder) noexcept {
    Allocator& allocator = buds.GetAllocator();
    // 뼈대의 색인에서 여기의 색인으로 간다. 버린 가지는 그 부모의 것이다.
    Array<uint32> branchPlaces(allocator);
    Array<uint32> pointPlaces(allocator);
    auto sized = branchPlaces.TryResize(skeleton.branches.Size());
    if (sized) {
        sized = pointPlaces.TryResize(skeleton.points.Size());
    }

    if (sized) {
        sized = buds.TryResize(skeleton.points.Size());
    }

    if (!sized) {
        return sized;
    }

    for (uint32 at = 0; at < pointOrder.Size(); ++at) {
        pointPlaces[pointOrder[at]] = at;
        buds[at].point = skeleton.points[pointOrder[at]];
        buds[at].growth = skeleton.growth[pointOrder[at]];
    }

    for (const uint32 index : branchOrder) {
        const PlantBranch& row = skeleton.branches[index];
        const Span<const uint32> points = skeleton.PointsOf(row);
        const uint32 parent = row.IsTrunk() ? NoPlantIndex : branchPlaces[tree.Parent(index)];
        if (!row.IsTrunk() && points.Size() < 2) {
            branchPlaces[index] = parent;
            continue;
        }

        branchPlaces[index] = static_cast<uint32>(branches.Size());
        GrowingBranch branch;
        branch.number = row.number;
        branch.plantNumber = row.plantNumber;
        branch.plantAge = row.plantAge;
        branch.key = row.key;
        branch.parent = parent;
        branch.attach = row.IsTrunk() ? NoPlantIndex : pointPlaces[points[0]];
        uint32 previous = branch.attach;
        for (usize at = row.IsTrunk() ? 0 : 1; at < points.Size(); ++at) {
            GrowingBud& bud = buds[pointPlaces[points[at]]];
            bud.previous = previous;
            bud.branch = branchPlaces[index];
            previous = pointPlaces[points[at]];
        }

        if (auto added = branches.TryPushBack(branch); !added) {
            return added;
        }
    }

    Relink();
    FillKeys();
    for (GrowingBud& bud : buds) {
        bud.isInput = PlantAge(bud) > 0;
    }

    return Result<void>::Success();
}

// 성장이 만들지 않은 뼈대에는 키가 없다.
void PlantGrowthState::FillKeys() noexcept {
    for (GrowingBud& bud : buds) {
        if (bud.growth.key == 0) {
            const uint64 plant = BranchOf(bud).plantNumber;
            bud.growth.key =
                PlantLineageKey(plant << 32 | bud.point.budNumber, PlantRandomUse::LostKey);
        }
    }

    for (GrowingBranch& branch : branches) {
        if (branch.key == 0) {
            branch.key = buds[branch.first].growth.key;
        }
    }
}

void PlantGrowthState::Relink() noexcept {
    for (GrowingBranch& branch : branches) {
        branch.first = NoPlantIndex;
        branch.last = NoPlantIndex;
    }

    for (uint32 index = 0; index < branches.Size(); ++index) {
        GrowingBranch& branch = branches[index];
        branch.trunk = branch.IsTrunk() ? index : branches[branch.parent].trunk;
    }

    for (uint32 index = 0; index < buds.Size(); ++index) {
        GrowingBud& bud = buds[index];
        GrowingBranch& branch = branches[bud.branch];
        bud.next = NoPlantIndex;
        if (branch.first == NoPlantIndex) {
            branch.first = index;
        } else {
            buds[bud.previous].next = index;
        }

        branch.last = index;
        bud.trunkLength = bud.growth.development.generation <= 1 || bud.previous == NoPlantIndex
                              ? bud.point.lengthFromRoot
                              : buds[bud.previous].trunkLength;
    }
}

Result<void> PlantGrowthState::Save(PlantSkeleton& skeleton) const noexcept {
    auto sized = skeleton.points.TryResize(buds.Size());
    if (sized) {
        sized = skeleton.growth.TryResize(buds.Size());
    }

    if (sized) {
        sized = skeleton.branches.TryResize(branches.Size());
    }

    if (sized) {
        sized = skeleton.branchPoints.TryReserve(buds.Size() + branches.Size());
    }

    if (!sized) {
        return sized;
    }

    for (usize index = 0; index < buds.Size(); ++index) {
        skeleton.points[index] = buds[index].point;
        skeleton.growth[index] = buds[index].growth;
    }

    for (usize index = 0; index < branches.Size(); ++index) {
        const GrowingBranch& branch = branches[index];
        PlantBranch& row = skeleton.branches[index];
        row.number = branch.number;
        row.plantNumber = branch.plantNumber;
        row.plantAge = branch.plantAge;
        row.key = branch.key;
        row.firstPoint = static_cast<uint32>(skeleton.branchPoints.Size());
        if (!branch.IsTrunk()) {
            const PlantBranch& parent = skeleton.branches[branch.parent];
            row.parentNumber = parent.number;
            row.generation = parent.generation + 1;
            if (auto added = skeleton.branchPoints.TryPushBack(branch.attach); !added) {
                return added;
            }
        }

        for (uint32 bud = branch.first; bud != NoPlantIndex; bud = buds[bud].next) {
            if (auto added = skeleton.branchPoints.TryPushBack(bud); !added) {
                return added;
            }
        }

        row.pointCount = static_cast<uint32>(skeleton.branchPoints.Size()) - row.firstPoint;
    }

    skeleton.nextBudNumber = nextBudNumber_;
    skeleton.nextBranchNumber = nextBranchNumber_;
    return Result<void>::Success();
}

Result<void> PlantGrowthState::AddBud(GrowingBud bud) noexcept {
    if (buds.Size() >= PlantSkeletonTree::MaxPoints || nextBudNumber_ == NoPlantIndex) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    const auto index = static_cast<uint32>(buds.Size());
    bud.point.budNumber = nextBudNumber_;
    bud.trunkLength = bud.growth.development.generation <= 1 ? bud.point.lengthFromRoot
                                                             : buds[bud.previous].trunkLength;
    if (auto added = buds.TryPushBack(bud); !added) {
        return added;
    }

    ++nextBudNumber_;
    GrowingBranch& branch = branches[bud.branch];
    if (branch.first == NoPlantIndex) {
        branch.first = index;
    } else {
        buds[bud.previous].next = index;
    }

    branch.last = index;
    return Result<void>::Success();
}

Result<uint32> PlantGrowthState::AddBranch(uint32 attach, uint64 key) noexcept {
    if (branches.Size() >= PlantSkeletonTree::MaxBranches || nextBranchNumber_ == NoPlantIndex) {
        return Result<uint32>::Failure(ErrorCode::CapacityExceeded);
    }

    const uint32 parent = buds[attach].branch;
    GrowingBranch branch;
    branch.number = nextBranchNumber_;
    branch.plantNumber = branches[parent].plantNumber;
    branch.key = key;
    branch.parent = parent;
    branch.trunk = branches[parent].trunk;
    branch.attach = attach;
    if (auto added = branches.TryPushBack(branch); !added) {
        return Result<uint32>::Failure(added.Error());
    }

    ++nextBranchNumber_;
    return Result<uint32>::Success(static_cast<uint32>(branches.Size() - 1));
}

Result<void> PlantGrowthState::Compact() noexcept {
    Allocator& allocator = buds.GetAllocator();
    Array<uint32> budPlaces(allocator);
    Array<uint32> branchPlaces(allocator);
    auto sized = budPlaces.TryResize(buds.Size());
    if (sized) {
        sized = branchPlaces.TryResize(branches.Size());
    }

    if (!sized) {
        return sized;
    }

    // 한 가지의 눈은 뿌리 쪽부터이므로 눈이 빠지면 그 끝 쪽도 빠진다.
    uint32 branchCount = 0;
    for (usize index = 0; index < branches.Size(); ++index) {
        GrowingBranch& branch = branches[index];
        if (!branch.IsTrunk()) {
            branch.isRemoved |= branches[branch.parent].isRemoved || buds[branch.attach].isRemoved;
        }

        for (uint32 bud = branch.first; bud != NoPlantIndex; bud = buds[bud].next) {
            const bool isCut = bud != branch.first && buds[buds[bud].previous].isRemoved;
            buds[bud].isRemoved |= branch.isRemoved || isCut;
        }

        branchPlaces[index] = branch.isRemoved ? NoPlantIndex : branchCount++;
    }

    uint32 budCount = 0;
    for (usize index = 0; index < buds.Size(); ++index) {
        budPlaces[index] = buds[index].isRemoved ? NoPlantIndex : budCount++;
    }

    if (budCount == buds.Size() && branchCount == branches.Size()) {
        return Result<void>::Success();
    }

    const auto moved = [](const Array<uint32>& places, uint32 index) noexcept {
        return index == NoPlantIndex ? NoPlantIndex : places[index];
    };
    for (usize index = 0; index < branches.Size(); ++index) {
        if (branchPlaces[index] != NoPlantIndex) {
            GrowingBranch branch = branches[index];
            branch.parent = moved(branchPlaces, branch.parent);
            branch.attach = moved(budPlaces, branch.attach);
            branches[branchPlaces[index]] = branch;
        }
    }

    for (usize index = 0; index < buds.Size(); ++index) {
        if (budPlaces[index] != NoPlantIndex) {
            GrowingBud bud = buds[index];
            bud.previous = moved(budPlaces, bud.previous);
            bud.branch = branchPlaces[bud.branch];
            buds[budPlaces[index]] = bud;
        }
    }

    // 줄이기만 하므로 실패하지 않는다.
    (void)branches.TryResize(branchCount);
    (void)buds.TryResize(budCount);
    Relink();
    return Result<void>::Success();
}

} // namespace rocks::plant
