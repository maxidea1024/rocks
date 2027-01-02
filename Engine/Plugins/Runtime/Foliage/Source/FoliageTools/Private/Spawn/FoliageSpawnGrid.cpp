// 크기가 크게 다른 원들에서 가까운 것을 찾는 격자(Docs/Design/Foliage 13.3절).
#include "FoliageSpawnGrid.h"

#include <Core/Move.h>
#include <Foliage/FoliageHash.h>

namespace rocks {

void FoliageSpawnGrid::Reset(double finestCell) noexcept {
    finestCell_ = finestCell;
    items_ = 0;
    entries_.Clear();
    for (usize& count : levelItems_) {
        count = 0;
    }

    for (uint32& head : heads_) {
        head = None;
    }
}

Result<void> FoliageSpawnGrid::Add(uint32 item, const Vec2d& place, double radius) noexcept {
    if (items_ + 1 > heads_.Size()) {
        const usize buckets = heads_.IsEmpty() ? FirstBuckets : heads_.Size() * 2;
        if (auto grown = Rehash(buckets); !grown) {
            return grown;
        }
    }

    if (item >= entries_.Size()) {
        if (auto made = entries_.TryResize(static_cast<usize>(item) + 1); !made) {
            return made;
        }
    }

    uint32 level = 0;
    while (level + 1 < LevelCount && CellSize(level) < radius * 2.0) {
        ++level;
    }

    Entry& entry = entries_[item];
    entry.level = level;
    entry.x = CellOf(place.x, CellSize(level));
    entry.y = CellOf(place.y, CellSize(level));

    uint32& head = heads_[BucketOf(level, entry.x, entry.y)];
    entry.next = head;
    head = item;
    ++levelItems_[level];
    ++items_;
    return Result<void>::Success();
}

void FoliageSpawnGrid::Remove(uint32 item) noexcept {
    if (item >= entries_.Size() || entries_[item].level == None) {
        return;
    }

    Entry& entry = entries_[item];
    uint32* link = &heads_[BucketOf(entry.level, entry.x, entry.y)];
    while (*link != item) {
        link = &entries_[*link].next;
    }

    *link = entry.next;
    --levelItems_[entry.level];
    --items_;
    entry = Entry{};
}

usize FoliageSpawnGrid::BucketOf(uint32 level, int64 x, int64 y) const noexcept {
    uint64 hash = AddFoliageHash(level, static_cast<uint64>(x));
    hash = AddFoliageHash(hash, static_cast<uint64>(y));
    return static_cast<usize>(hash & (heads_.Size() - 1));
}

Result<void> FoliageSpawnGrid::Rehash(usize buckets) noexcept {
    Array<uint32> heads(FoliageAllocator());
    if (auto made = heads.TryResize(buckets); !made) {
        return made;
    }

    heads_ = Move(heads);
    for (uint32& head : heads_) {
        head = None;
    }

    for (usize item = 0; item < entries_.Size(); ++item) {
        Entry& entry = entries_[item];
        if (entry.level == None) {
            continue;
        }

        uint32& head = heads_[BucketOf(entry.level, entry.x, entry.y)];
        entry.next = head;
        head = static_cast<uint32>(item);
    }

    return Result<void>::Success();
}

} // namespace rocks
