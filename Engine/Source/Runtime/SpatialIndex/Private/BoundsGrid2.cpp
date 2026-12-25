#include <Base/NumericLimits.h>
#include <SpatialIndex/BoundsGrid2.h>

// 2D 균일 격자의 변경과 검사다(Docs/Design/SpatialIndex.ko.md 5.3절). 변경은 새 짝을 다 만든 뒤 옛
// 짝을 지운다. 그래서 할당에 실패해도 옛 상태가 남고, 같은 셀이 비었다가 다시 생기지 않는다.
namespace rocks::spatial {

using detail::GridCellKey;
using detail::GridCellRange;
using detail::GridEntry;
using detail::GridRecord;
using detail::NoGridEntry;

Result<BoundsGrid2> BoundsGrid2::TryCreate(const BoundsGridConfig& config,
                                           Allocator& allocator) noexcept {
    if (!math::IsFinite(config.cellSize) || !(config.cellSize > 0.0) ||
        config.maxCellsPerItem == 0) {
        return Result<BoundsGrid2>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<BoundsGrid2>::Success(BoundsGrid2(config, allocator));
}

BoundsGrid2::BoundsGrid2(const BoundsGridConfig& config, Allocator& allocator) noexcept
    : config_(config), records_(allocator), entries_(allocator), cells_(allocator),
      large_(allocator) {
}

BoundsGrid2::BoundsGrid2(BoundsGrid2&& other) noexcept
    : config_(other.config_), records_(Move(other.records_)), entries_(Move(other.entries_)),
      cells_(Move(other.cells_)), large_(Move(other.large_)) {
    other.access_.CheckIdle("BoundsGrid2 moved during a query");
}

BoundsGrid2& BoundsGrid2::operator=(BoundsGrid2&& other) noexcept {
    if (this != &other) {
        access_.CheckIdle("BoundsGrid2 assigned during a query");
        other.access_.CheckIdle("BoundsGrid2 moved during a query");
        config_ = other.config_;
        records_ = Move(other.records_);
        entries_ = Move(other.entries_);
        cells_ = Move(other.cells_);
        large_ = Move(other.large_);
    }

    return *this;
}

Result<void> BoundsGrid2::CheckHandle(BoundsGridHandle handle) const noexcept {
    if (handle.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return records_.IsValid(handle.slot) ? Result<void>::Success()
                                         : Result<void>::Failure(ErrorCode::StaleHandle);
}

int32 BoundsGrid2::CellOf(double coordinate, bool& inside) const noexcept {
    const double cell = math::Floor(coordinate / config_.cellSize);
    constexpr double Lowest = NumericLimits<int32>::Min();
    constexpr double Highest = NumericLimits<int32>::Max();
    if (cell < Lowest) {
        inside = false;
        return NumericLimits<int32>::Min();
    }

    if (cell > Highest) {
        inside = false;
        return NumericLimits<int32>::Max();
    }

    return static_cast<int32>(cell);
}

GridCellRange BoundsGrid2::RangeOf(const Box2<double>& bounds, bool& inside) const noexcept {
    return {.minX = CellOf(bounds.min.x, inside),
            .minY = CellOf(bounds.min.y, inside),
            .maxX = CellOf(bounds.max.x, inside),
            .maxY = CellOf(bounds.max.y, inside)};
}

bool BoundsGrid2::FitsCells(const GridCellRange& range, bool inside) const noexcept {
    return inside && !range.Exceeds(config_.maxCellsPerItem);
}

void BoundsGrid2::DropEmptyCells(const GridCellRange& range) noexcept {
    for (int64 y = range.minY; y <= range.maxY; ++y) {
        for (int64 x = range.minX; x <= range.maxX; ++x) {
            const uint64 key = GridCellKey(static_cast<int32>(x), static_cast<int32>(y));
            const uint32* first = cells_.Find(key);
            if (first != nullptr && *first == NoGridEntry) {
                (void)cells_.Erase(key);
            }
        }
    }
}

Result<uint32> BoundsGrid2::LinkCells(uint32 slot, const GridCellRange& range) noexcept {
    const uint32 count = static_cast<uint32>(range.Width() * range.Height());
    if (auto reserved = entries_.TryReserveAdditional(count); !reserved) {
        return Result<uint32>::Failure(reserved.Error());
    }

    // 셀을 먼저 모두 만든다. 여기까지가 실패할 수 있는 일이다.
    for (int64 y = range.minY; y <= range.maxY; ++y) {
        for (int64 x = range.minX; x <= range.maxX; ++x) {
            const uint64 key = GridCellKey(static_cast<int32>(x), static_cast<int32>(y));
            if (auto cell = cells_.FindOrAdd(key, NoGridEntry); !cell) {
                DropEmptyCells(range);
                return Result<uint32>::Failure(cell.Error());
            }
        }
    }

    uint32 head = NoGridEntry;
    for (int64 y = range.minY; y <= range.maxY; ++y) {
        for (int64 x = range.minX; x <= range.maxX; ++x) {
            const uint64 key = GridCellKey(static_cast<int32>(x), static_cast<int32>(y));
            uint32& first = *cells_.Find(key);
            const uint32 made = entries_.AllocateReserved();
            entries_[made] = GridEntry{.cell = key,
                                       .slot = slot,
                                       .previousInCell = NoGridEntry,
                                       .nextInCell = first,
                                       .nextInItem = head};
            if (first != NoGridEntry) {
                entries_[first].previousInCell = made;
            }

            first = made;
            head = made;
        }
    }

    return Result<uint32>::Success(head);
}

void BoundsGrid2::UnlinkCells(uint32 firstEntry) noexcept {
    for (uint32 at = firstEntry; at != NoGridEntry;) {
        const GridEntry entry = entries_[at];
        if (entry.nextInCell != NoGridEntry) {
            entries_[entry.nextInCell].previousInCell = entry.previousInCell;
        }

        if (entry.previousInCell != NoGridEntry) {
            entries_[entry.previousInCell].nextInCell = entry.nextInCell;
        } else if (entry.nextInCell != NoGridEntry) {
            *cells_.Find(entry.cell) = entry.nextInCell;
        } else {
            (void)cells_.Erase(entry.cell);
        }

        entries_.Free(at);
        at = entry.nextInItem;
    }
}

void BoundsGrid2::RemoveLarge(uint32 index) noexcept {
    const uint32 last = large_[large_.Size() - 1];
    large_[index] = last;
    records_.ElementAt(last).largeIndex = index;
    (void)large_.TryRemoveAt(large_.Size() - 1);
}

BoundsGridHit BoundsGrid2::HitOf(uint32 slot) const noexcept {
    const GridRecord& record = records_.ElementAt(slot);
    return {.handle = {records_.HandleAt(slot)},
            .userValue = record.userValue,
            .bounds = record.bounds};
}

Result<BoundsGridHandle> BoundsGrid2::TryAdd(const Box2<double>& bounds,
                                             uint64 userValue) noexcept {
    using Added = Result<BoundsGridHandle>;
    if (!bounds.IsValid()) {
        return Added::Failure(ErrorCode::InvalidArgument);
    }

    const WriteAccessScope write(access_);
    bool inside = true;
    GridRecord record{.bounds = bounds, .userValue = userValue, .range = RangeOf(bounds, inside)};
    auto handle = records_.TryEmplace(record);
    if (!handle) {
        return Added::Failure(handle.Error());
    }

    const uint32 slot = handle.Value().index;
    GridRecord& stored = records_.ElementAt(slot);
    Result<void> placed = Result<void>::Success();
    if (FitsCells(stored.range, inside)) {
        auto linked = LinkCells(slot, stored.range);
        if (linked) {
            stored.firstEntry = linked.Value();
        } else {
            placed = Result<void>::Failure(linked.Error());
        }
    } else {
        placed = large_.TryPushBack(slot);
        stored.largeIndex = static_cast<uint32>(large_.Size() - (placed ? 1 : 0));
    }

    if (!placed) {
        (void)records_.TryRemove(handle.Value());
        return Added::Failure(placed.Error());
    }

    return Added::Success({handle.Value()});
}

Result<void> BoundsGrid2::TryRemove(BoundsGridHandle handle) noexcept {
    if (auto valid = CheckHandle(handle); !valid) {
        return valid;
    }

    const WriteAccessScope write(access_);
    const GridRecord& record = records_[handle.slot];
    if (record.largeIndex != NoGridEntry) {
        RemoveLarge(record.largeIndex);
    } else {
        UnlinkCells(record.firstEntry);
    }

    return records_.TryRemove(handle.slot);
}

Result<void> BoundsGrid2::TryUpdateBounds(BoundsGridHandle handle,
                                          const Box2<double>& bounds) noexcept {
    if (auto valid = CheckHandle(handle); !valid) {
        return valid;
    }

    if (!bounds.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const WriteAccessScope write(access_);
    GridRecord& record = records_[handle.slot];
    bool inside = true;
    const GridCellRange range = RangeOf(bounds, inside);
    const bool fits = FitsCells(range, inside);
    const bool large = record.largeIndex != NoGridEntry;
    if (fits && (large || !(range == record.range))) {
        auto linked = LinkCells(handle.slot.index, range);
        if (!linked) {
            return Result<void>::Failure(linked.Error());
        }

        if (large) {
            RemoveLarge(record.largeIndex);
            record.largeIndex = NoGridEntry;
        } else {
            UnlinkCells(record.firstEntry);
        }

        record.firstEntry = linked.Value();
    } else if (!fits && !large) {
        if (auto pushed = large_.TryPushBack(handle.slot.index); !pushed) {
            return pushed;
        }

        UnlinkCells(record.firstEntry);
        record.firstEntry = NoGridEntry;
        record.largeIndex = static_cast<uint32>(large_.Size() - 1);
    }

    record.bounds = bounds;
    record.range = range;
    return Result<void>::Success();
}

Result<void> BoundsGrid2::TryReserve(uint32 count) noexcept {
    const WriteAccessScope write(access_);
    return records_.TryReserve(count);
}

void BoundsGrid2::Clear() noexcept {
    const WriteAccessScope write(access_);
    records_.Clear();
    entries_.Clear();
    cells_.Clear();
    large_.Clear();
}

Optional<BoundsGridHit> BoundsGrid2::Find(BoundsGridHandle handle) const noexcept {
    const ReadAccessScope read(access_);
    return records_.IsValid(handle.slot) ? Optional<BoundsGridHit>(HitOf(handle.slot.index))
                                         : Optional<BoundsGridHit>();
}

BoundsGridStats BoundsGrid2::Stats() const noexcept {
    const ReadAccessScope read(access_);
    return {.items = static_cast<uint32>(records_.Size()),
            .largeItems = static_cast<uint32>(large_.Size()),
            .cells = static_cast<uint32>(cells_.Count()),
            .memberships = entries_.LiveCount()};
}

bool BoundsGrid2::IsConsistent() const noexcept {
    const ReadAccessScope read(access_);
    uint64 memberships = 0;
    usize large = 0;
    for (usize slot = 0; slot < records_.SlotCount(); ++slot) {
        if (!records_.IsOccupiedAt(slot)) {
            continue;
        }

        const GridRecord& record = records_.ElementAt(slot);
        bool inside = true;
        const GridCellRange range = RangeOf(record.bounds, inside);
        if (!(range == record.range)) {
            return false;
        }

        if (!FitsCells(range, inside)) {
            ++large;
            if (record.firstEntry != NoGridEntry || record.largeIndex >= large_.Size() ||
                large_[record.largeIndex] != slot) {
                return false;
            }

            continue;
        }

        if (record.largeIndex != NoGridEntry) {
            return false;
        }

        // 덮는 셀마다 짝이 하나씩 있다(수가 같고 모두 범위 안이며 키가 서로 다르다).
        const uint64 expected = range.Width() * range.Height();
        uint64 found = 0;
        for (uint32 at = record.firstEntry; at != NoGridEntry; at = entries_[at].nextInItem) {
            const GridEntry& entry = entries_[at];
            const int32 x = static_cast<int32>(static_cast<uint32>(entry.cell >> 32));
            const int32 y = static_cast<int32>(static_cast<uint32>(entry.cell));
            if (entry.slot != slot || !range.Contains(x, y) || ++found > expected) {
                return false;
            }

            for (uint32 next = entry.nextInItem; next != NoGridEntry;
                 next = entries_[next].nextInItem) {
                if (entries_[next].cell == entry.cell) {
                    return false;
                }
            }
        }

        if (found != expected) {
            return false;
        }

        memberships += found;
    }

    // 셀 목록의 짝을 모두 세면 대상 쪽 수와 같다. 빈 셀은 없다.
    uint64 listed = 0;
    bool linked = true;
    cells_.ForEach([&](uint64 key, uint32 first) noexcept {
        uint32 previous = NoGridEntry;
        linked = linked && first != NoGridEntry;
        for (uint32 at = first; linked && at != NoGridEntry; at = entries_[at].nextInCell) {
            linked = entries_[at].cell == key && entries_[at].previousInCell == previous &&
                     ++listed <= memberships;
            previous = at;
        }
    });

    return linked && listed == memberships && memberships == entries_.LiveCount() &&
           large == large_.Size();
}

} // namespace rocks::spatial
