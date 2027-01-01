// 식물 뼈대의 복사와 크기(Docs/Design/Foliage 15.2절).
#include <PlantGraphTools/Skeleton/PlantSkeleton.h>

namespace rocks::plant {

namespace {

template <class T>
Result<void> CopyPlantRows(Array<T>& to, const Array<T>& from) noexcept {
    to.Clear();
    return to.TryAppend(from);
}

} // namespace

Result<void> PlantSkeleton::CopyFrom(const PlantSkeleton& other) noexcept {
    if (&other == this) {
        return Result<void>::Success();
    }

    if (auto copied = CopyPlantRows(points, other.points); !copied) {
        return copied;
    }

    if (auto copied = CopyPlantRows(growth, other.growth); !copied) {
        return copied;
    }

    if (auto copied = CopyPlantRows(branches, other.branches); !copied) {
        return copied;
    }

    nextBudNumber = other.nextBudNumber;
    nextBranchNumber = other.nextBranchNumber;
    return CopyPlantRows(branchPoints, other.branchPoints);
}

usize PlantSkeleton::ByteSize() const noexcept {
    return points.Capacity() * sizeof(PlantPoint) + growth.Capacity() * sizeof(PlantBudGrowth) +
           branches.Capacity() * sizeof(PlantBranch) + branchPoints.Capacity() * sizeof(uint32);
}

} // namespace rocks::plant
