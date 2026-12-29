#include <NetReplication/NetInterestGrid.h>

#include <Core/Assert.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Math/MathUtility.h>
#include <NetBase/NetMemory.h>
#include <NetReplication/NetCapacity.h>

namespace rocks::net {

namespace {

// 층 0의 칸은 정한 크기의 이만큼분의 1이다. 층마다 두 배다.
constexpr double SmallestDivisor = 1'024.0;
constexpr double MaxCellNumber = 1'073'741'824.0; // 2^30
// 칸 번호를 구할 때의 반올림보다 넉넉하다. 한 변과 거의 같은 거리에서 번호가 2 다르게 나올 수 있다.
constexpr double SideMargin = 1.000001;
// 이보다 먼 차이는 어느 반경에도 닿지 않는다. 제곱의 합이 int32를 넘지 않게 자른다.
constexpr int32 FarUnits = 4'096;
// 시점은 바로 옆 칸에 있다. 칸 번호가 잘린 곳에서만 더 멀다.
constexpr double SpotLimit = 1'048'576.0;

// 줄인 반경마다의 한계의 제곱이다. 줄인 자리는 축마다 1보다 적게 어긋나고, 반경은 올렸다. 남은 1은
// 배정도의 반올림의 몫이다.
struct Limits {
    int32 outer[256] = {};
    int32 inner[256] = {};
};

constexpr Limits MakeLimits() noexcept {
    Limits limits;
    for (int32 reach = 0; reach < 256; ++reach) {
        const int32 outer = (reach * 11 + 9) / 10 + 1;
        const int32 inner = reach > 2 ? reach - 2 : 0;
        limits.outer[reach] = outer * outer;
        limits.inner[reach] = inner * inner;
    }

    return limits;
}

constexpr Limits ReachLimits = MakeLimits();
static_assert(NetInterestKeepScale == 1.1, "MakeLimits multiplies by 11 / 10");

} // namespace

NetInterestGrid::NetInterestGrid() noexcept
    : entries_(NetAllocator()), buckets_(NetAllocator()), blocks_(NetAllocator()) {
}

Result<void> NetInterestGrid::TryCover(uint32 count) noexcept {
    ROCKS_ASSERT(count <= uint32{1} << IndexBits);
    if (count <= entries_.Size()) {
        return Result<void>::Success();
    }

    usize bucketCount = buckets_.IsEmpty() ? 16 : buckets_.Size();
    while (bucketCount < count) {
        bucketCount *= 2;
    }

    // 쓰는 묶음은 꽉 차 있으므로 이보다 많을 수 없다. 0번은 쓰지 않는다.
    const usize blockCount = usize{count} / BlockSlots + 1;
    if (auto reserved = entries_.TryReserve(count); !reserved) {
        return reserved;
    }

    if (auto reserved = blocks_.TryReserve(blockCount); !reserved) {
        return reserved;
    }

    if (auto reserved = buckets_.TryReserve(bucketCount); !reserved) {
        return reserved;
    }

    // 자리를 모두 잡았으므로 아래는 실패하지 않는다.
    const bool isRehashed = bucketCount != buckets_.Size();
    const usize firstNew = math::Max(blocks_.Size(), usize{1});
    (void)buckets_.TryResize(bucketCount);
    (void)blocks_.TryResize(math::Max(blocks_.Size(), blockCount));
    if (isRehashed) {
        LinkAll();
    } else {
        for (usize block = firstNew; block < blocks_.Size(); ++block) {
            blocks_[block].next = freeBlock_;
            freeBlock_ = static_cast<uint32>(block);
        }
    }

    (void)entries_.TryResize(count);
    return Result<void>::Success();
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
    return static_cast<uint32>(HashCombine(MixHash(key), layer) & (buckets_.Size() - 1));
}

NetInterestGrid::Spot NetInterestGrid::SpotOf(const Vec3d& view, const Cell& cell,
                                              uint32 layer) const noexcept {
    const double side = SideOf(layer);
    const double unit = side / SideUnits;
    const auto units = [unit](double value) noexcept {
        return static_cast<int32>(math::Clamp(math::Floor(value / unit), -SpotLimit, SpotLimit));
    };
    return Spot{
        .x = units(view.x - cell.x * side), .y = units(view.y - cell.y * side), .z = units(view.z)};
}

NetInterestGrid::Sorted NetInterestGrid::Sort(const Block& block, const Spot& spot) noexcept {
    // 앞의 반복은 자리마다 같은 셈이라 컴파일러가 묶어 한다.
    int32 nearest[BlockSlots];
    int32 farthest[BlockSlots];
    for (uint32 slot = 0; slot < BlockSlots; ++slot) {
        const int32 x = math::Min(math::Abs(block.x[slot] - spot.x), FarUnits);
        const int32 y = math::Min(math::Abs(block.y[slot] - spot.y), FarUnits);
        const int32 z = math::Min(math::Abs(block.z[slot] - spot.z), FarUnits);
        const int32 lowX = math::Max(x - 1, 0);
        const int32 lowY = math::Max(y - 1, 0);
        const int32 lowZ = math::Max(z - 1, 0);
        nearest[slot] = lowX * lowX + lowY * lowY + lowZ * lowZ;
        farthest[slot] = (x + 1) * (x + 1) + (y + 1) * (y + 1) + (z + 1) * (z + 1);
    }

    Sorted sorted;
    for (uint32 slot = 0; slot < BlockSlots; ++slot) {
        const uint8 reach = block.reach[slot];
        const bool isUnknown = reach == AlwaysMeasure;
        const bool isKept = isUnknown || nearest[slot] <= ReachLimits.outer[reach];
        const bool isInside = !isUnknown && farthest[slot] <= ReachLimits.inner[reach];
        sorted.kept |= static_cast<uint32>(isKept) << slot;
        sorted.inside |= static_cast<uint32>(isInside) << slot;
    }

    return sorted;
}

NetInterestGrid::Reduced NetInterestGrid::Reduce(const Entry& entry) const noexcept {
    const double side = SideOf(entry.layer);
    const double unit = side / SideUnits;
    const auto offset = [&](double value, int32 cell) noexcept {
        return static_cast<uint8>(
            math::Clamp(math::Floor((value - cell * side) / unit), 0.0, SideUnits - 1.0));
    };
    const auto isCut = [](int32 cell) noexcept {
        return math::Abs(cell) >= static_cast<int32>(MaxCellNumber);
    };
    const double z = math::Floor(entry.center.z / unit);
    const double reach = math::Ceil(entry.reach / unit);
    // 잘린 칸의 것은 모서리에서 256 단위보다 멀 수 있다.
    const bool isExact = math::Abs(z) <= NumericLimits<int16>::Max() && reach < AlwaysMeasure &&
                         !isCut(entry.cell.x) && !isCut(entry.cell.y);
    return Reduced{.x = offset(entry.center.x, entry.cell.x),
                   .y = offset(entry.center.y, entry.cell.y),
                   .reach = isExact ? static_cast<uint8>(reach) : AlwaysMeasure,
                   .z = isExact ? static_cast<int16>(z) : int16{0}};
}

void NetInterestGrid::Write(uint32 block, uint32 slot, uint32 index) noexcept {
    const Reduced reduced = Reduce(entries_[index]);
    Block& into = blocks_[block];
    into.indices[slot] = index;
    into.x[slot] = reduced.x;
    into.y[slot] = reduced.y;
    into.z[slot] = reduced.z;
    into.reach[slot] = reduced.reach;
}

uint32& NetInterestGrid::LooseOf(const Entry& entry) noexcept {
    return entry.layer == Everywhere ? everywhere_
                                     : buckets_[BucketOf(entry.cell, entry.layer)].loose;
}

void NetInterestGrid::PutLoose(uint32 index) noexcept {
    Entry& entry = entries_[index];
    uint32& head = LooseOf(entry);
    entry.isPacked = 0;
    entry.prev = 0;
    entry.next = head;
    if (head != 0) {
        entries_[head].prev = index;
    }

    head = index;
}

void NetInterestGrid::TakeLoose(uint32 index) noexcept {
    const Entry& entry = entries_[index];
    if (entry.prev != 0) {
        entries_[entry.prev].next = entry.next;
    } else {
        LooseOf(entry) = entry.next;
    }

    if (entry.next != 0) {
        entries_[entry.next].prev = entry.prev;
    }
}

uint32 NetInterestGrid::FindLoose(const Entry& of, uint32* found, uint32 most) noexcept {
    uint32 count = 0;
    for (uint32 at = LooseOf(of); at != 0 && count < most; at = entries_[at].next) {
        if (entries_[at].layer == of.layer && entries_[at].cell == of.cell) {
            found[count++] = at;
        }
    }

    return count;
}

void NetInterestGrid::Pack(const uint32* members) noexcept {
    ROCKS_ASSERT(freeBlock_ != 0);
    const uint32 number = freeBlock_;
    Block& block = blocks_[number];
    freeBlock_ = block.next;
    block.cell = entries_[members[0]].cell;
    block.layer = entries_[members[0]].layer;
    for (uint32 slot = 0; slot < BlockSlots; ++slot) {
        TakeLoose(members[slot]);
        Entry& entry = entries_[members[slot]];
        entry.isPacked = 1;
        entry.next = number;
        entry.prev = slot;
        Write(number, slot, members[slot]);
    }

    uint32& head = buckets_[BucketOf(block.cell, block.layer)].blocks;
    block.prev = 0;
    block.next = head;
    if (head != 0) {
        blocks_[head].prev = number;
    }

    head = number;
}

void NetInterestGrid::Unpack(uint32 number) noexcept {
    Block& block = blocks_[number];
    if (block.prev != 0) {
        blocks_[block.prev].next = block.next;
    } else {
        buckets_[BucketOf(block.cell, block.layer)].blocks = block.next;
    }

    if (block.next != 0) {
        blocks_[block.next].prev = block.prev;
    }

    block.next = freeBlock_;
    freeBlock_ = number;
    for (const uint32 member : block.indices) {
        PutLoose(member);
    }
}

void NetInterestGrid::Link(uint32 index) noexcept {
    const Entry& entry = entries_[index];
    ++counts_[entry.layer];
    PutLoose(index);
    if (entry.layer == Everywhere) {
        return;
    }

    uint32 mates[BlockSlots];
    if (FindLoose(entry, mates, BlockSlots) == BlockSlots) {
        Pack(mates);
    }
}

void NetInterestGrid::Unlink(uint32 index) noexcept {
    const Entry& entry = entries_[index];
    --counts_[entry.layer];
    if (entry.isPacked != 0) {
        const uint32 block = entry.next;
        const uint32 slot = entry.prev;
        uint32 mate = 0;
        if (FindLoose(entry, &mate, 1) != 0) {
            // 빈자리를 메운다. 묶음은 언제나 꽉 차 있다.
            TakeLoose(mate);
            entries_[mate].isPacked = 1;
            entries_[mate].next = block;
            entries_[mate].prev = slot;
            Write(block, slot, mate);
            return;
        }

        Unpack(block);
    }

    TakeLoose(index);
}

void NetInterestGrid::LinkAll() noexcept {
    for (Bucket& bucket : buckets_) {
        bucket = Bucket{};
    }

    freeBlock_ = 0;
    for (uint32 block = 1; block < blocks_.Size(); ++block) {
        blocks_[block].next = freeBlock_;
        freeBlock_ = block;
    }

    for (uint32 layer = 0; layer < LayerCount; ++layer) {
        counts_[layer] = 0;
    }

    for (uint32 index = 1; index < entries_.Size(); ++index) {
        if (entries_[index].layer < LayerCount) {
            Link(index);
        }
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
        // 줄인 값이 같으면 묶음은 읽지도 않는다. 걷는 것은 여러 패스에 한 번만 달라진다.
        const bool isStale = entry.isPacked != 0 && !(Reduce(entry) == Reduce(next));
        entry.center = next.center;
        entry.reach = next.reach;
        if (isStale) {
            Write(entry.next, entry.prev, index);
        }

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

    cellSize_ = next;
    for (Entry& entry : entries_) {
        if (entry.layer < LayerCount) {
            Locate(entry, entry.reach);
        }
    }

    LinkAll();
}

} // namespace rocks::net
