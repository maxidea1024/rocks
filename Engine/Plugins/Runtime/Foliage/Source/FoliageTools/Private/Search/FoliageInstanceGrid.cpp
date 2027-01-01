#include <FoliageTools/Search/FoliageInstanceGrid.h>

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Foliage/FoliageAllocator.h>

namespace rocks {

FoliageInstanceGrid::FoliageInstanceGrid() noexcept
    : entries_(FoliageAllocator()), heads_(FoliageAllocator()) {
}

IntVec2 FoliageInstanceGrid::SquareAt(double x, double y) noexcept {
    constexpr double Lowest = static_cast<double>(NumericLimits<int32>::Lowest());
    constexpr double Highest = static_cast<double>(NumericLimits<int32>::Max());
    return IntVec2(static_cast<int32>(math::Clamp(math::Floor(x / SquareSize), Lowest, Highest)),
                   static_cast<int32>(math::Clamp(math::Floor(y / SquareSize), Lowest, Highest)));
}

Result<void> FoliageInstanceGrid::Add(uint32 id, const Vector3<float>& position) noexcept {
    if (free_ == NoEntry && entries_.Size() >= static_cast<usize>(NoEntry)) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    if (free_ == NoEntry) {
        if (auto reserved = entries_.TryReserve(entries_.Size() + 1); !reserved) {
            return reserved;
        }
    }

    auto head = heads_.FindOrAdd(SquareAt(position.x, position.y), NoEntry);
    if (!head) {
        return Result<void>::Failure(head.Error());
    }

    uint32 index = free_;
    if (index == NoEntry) {
        index = static_cast<uint32>(entries_.Size());
        (void)entries_.TryPushBack(Entry{});
    } else {
        free_ = entries_[index].next;
    }

    uint32& first = *head.Value().value;
    entries_[index] = Entry{position, id, first};
    first = index;
    ++count_;
    return Result<void>::Success();
}

bool FoliageInstanceGrid::Remove(uint32 id, const Vector3<float>& position) noexcept {
    const IntVec2 square = SquareAt(position.x, position.y);
    uint32* link = heads_.Find(square);
    while (link != nullptr && *link != NoEntry) {
        const uint32 index = *link;
        if (entries_[index].id != id) {
            link = &entries_[index].next;
            continue;
        }

        *link = entries_[index].next;
        entries_[index].next = free_;
        free_ = index;
        --count_;
        const uint32* head = heads_.Find(square);
        if (head != nullptr && *head == NoEntry) {
            heads_.Erase(square);
        }

        return true;
    }

    return false;
}

void FoliageInstanceGrid::Clear() noexcept {
    entries_.Clear();
    heads_.Clear();
    free_ = NoEntry;
    count_ = 0;
}

} // namespace rocks
