#include <NetReplication/NetInterestGrid.h>

#include <Core/Assert.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Math/MathUtility.h>
#include <NetBase/NetMemory.h>

namespace rocks::net {

namespace {

// 층 0의 칸은 정한 크기의 이만큼분의 1이다. 층마다 두 배다.
constexpr double SmallestDivisor = 1'024.0;
constexpr double MaxCellNumber = 1'073'741'824.0; // 2^30
// 칸 번호를 구할 때의 반올림보다 넉넉하다. 한 변과 거의 같은 거리에서 번호가 2 다르게 나올 수 있다.
constexpr double SideMargin = 1.000001;

} // namespace

NetInterestGrid::NetInterestGrid() noexcept : entries_(NetAllocator()), heads_(NetAllocator()) {
}

Result<void> NetInterestGrid::TryCover(uint32 count) noexcept {
    if (count <= entries_.Size()) {
        return Result<void>::Success();
    }

    usize buckets = heads_.IsEmpty() ? 16 : heads_.Size();
    while (buckets < count) {
        buckets *= 2;
    }

    if (auto reserved = entries_.TryEnsureCapacity(count); !reserved) {
        return reserved;
    }

    if (buckets != heads_.Size()) {
        if (auto grown = heads_.TryResize(buckets); !grown) {
            return grown;
        }

        for (uint32& head : heads_) {
            head = 0;
        }

        for (uint32 index = 1; index < entries_.Size(); ++index) {
            Entry& entry = entries_[index];
            if (entry.layer < LayerCount) {
                --counts_[entry.layer];
                Link(index);
            }
        }
    }

    return entries_.TryResize(count);
}

double NetInterestGrid::SideOf(uint32 layer) const noexcept {
    return cellSize_ * static_cast<double>(uint64{1} << layer) / SmallestDivisor;
}

NetInterestGrid::Cell NetInterestGrid::CellOf(const Vec3d& point, uint32 layer) const noexcept {
    const double side = SideOf(layer);
    const auto number = [side](double value) noexcept {
        return static_cast<int32>(
            math::Clamp(math::Floor(value / side), -MaxCellNumber, MaxCellNumber));
    };
    return Cell{.x = number(point.x), .y = number(point.y)};
}

uint32 NetInterestGrid::BucketOf(const Cell& cell, uint32 layer) const noexcept {
    const uint64 key = uint64{static_cast<uint32>(cell.x)} << 32 | static_cast<uint32>(cell.y);
    return static_cast<uint32>(HashCombine(MixHash(key), layer) & (heads_.Size() - 1));
}

uint32& NetInterestGrid::HeadOf(const Entry& entry) noexcept {
    return entry.layer == Everywhere ? everywhere_ : heads_[BucketOf(entry.cell, entry.layer)];
}

void NetInterestGrid::Link(uint32 index) noexcept {
    Entry& entry = entries_[index];
    uint32& head = HeadOf(entry);
    entry.prev = 0;
    entry.next = head;
    if (head != 0) {
        entries_[head].prev = index;
    }

    head = index;
    if (entry.layer < LayerCount) {
        ++counts_[entry.layer];
    }
}

void NetInterestGrid::Unlink(uint32 index) noexcept {
    Entry& entry = entries_[index];
    if (entry.layer < LayerCount) {
        --counts_[entry.layer];
    }

    if (entry.prev != 0) {
        entries_[entry.prev].next = entry.next;
    } else {
        HeadOf(entry) = entry.next;
    }

    if (entry.next != 0) {
        entries_[entry.next].prev = entry.prev;
    }
}

void NetInterestGrid::Locate(Entry& entry, double reach) const noexcept {
    constexpr double Spread = NetInterestKeepScale * SideMargin;
    uint32 layer = 0;
    while (layer + 1 < LayerCount && SideOf(layer) < reach * Spread) {
        ++layer;
    }

    entry.reach = math::Min(reach, SideOf(layer) / Spread);
    entry.layer = static_cast<uint8>(layer);
    entry.cell = CellOf(entry.center, layer);
}

bool NetInterestGrid::Place(uint32 index, const Vec3d& center, double reach) noexcept {
    ROCKS_ASSERT(index != 0 && index < entries_.Size() && center.IsFinite() && reach >= 0.0);
    Entry& entry = entries_[index];
    Entry next = entry;
    next.center = center;
    Locate(next, reach);
    if (next.layer == entry.layer && next.cell == entry.cell) {
        entry.center = next.center;
        entry.reach = next.reach;
        return false;
    }

    Remove(index);
    entry = next;
    Link(index);
    return true;
}

void NetInterestGrid::PlaceEverywhere(uint32 index) noexcept {
    ROCKS_ASSERT(index != 0 && index < entries_.Size());
    if (!IsEverywhere(index)) {
        Remove(index);
        entries_[index].layer = Everywhere;
        Link(index);
    }
}

void NetInterestGrid::Remove(uint32 index) noexcept {
    if (Contains(index)) {
        Unlink(index);
        entries_[index].layer = Absent;
    }
}

void NetInterestGrid::SetCellSize(double size) noexcept {
    const double next =
        math::IsFinite(size) ? math::Clamp(size, MinCellSize, MaxCellSize) : DefaultCellSize;
    if (next == cellSize_) {
        return;
    }

    for (uint32 index = 1; index < entries_.Size(); ++index) {
        if (entries_[index].layer < LayerCount) {
            Unlink(index);
        }
    }

    cellSize_ = next;
    for (uint32 index = 1; index < entries_.Size(); ++index) {
        Entry& entry = entries_[index];
        if (entry.layer < LayerCount) {
            Locate(entry, entry.reach);
            Link(index);
        }
    }
}

} // namespace rocks::net
