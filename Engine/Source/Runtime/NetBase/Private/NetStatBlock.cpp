#include <NetBase/NetStatBlock.h>

#include <Base/NumericLimits.h>
#include <Core/Assert.h>
#include <NetBase/NetMemory.h>
#include <NetBase/NetStatRegistry.h>
#include <Platform/Fatal.h>
#include <Platform/PlatformMath.h>

namespace rocks::net {
namespace {

constexpr uint32 SumCell = NetHistogramBucketCount;
constexpr uint32 MinimumCell = SumCell + 1;
constexpr uint32 MaximumCell = SumCell + 2;
static_assert(MaximumCell + 1 == NetStatHistogramCells);

// 아직 넣지 않은 gauge와 히스토그램의 최소·최대다. 유한하지 않은 값은 넣을 수 없으므로 겹치지
// 않는다.
constexpr uint64 UnsetBits = NumericLimits<uint64>::Max();

uint64 LoadCell(uint64& cell) noexcept {
    return platform::AtomicRef<uint64>(cell).Load<platform::MemoryOrder::Relaxed>();
}

void StoreCell(uint64& cell, uint64 bits) noexcept {
    platform::AtomicRef<uint64>(cell).Store<platform::MemoryOrder::Relaxed>(bits);
}

double LoadReal(uint64& cell) noexcept {
    const uint64 bits = LoadCell(cell);
    return bits == UnsetBits ? 0.0 : platform::BitCast<double>(bits);
}

void StoreReal(uint64& cell, double value) noexcept {
    StoreCell(cell, platform::BitCast<uint64>(value));
}

} // namespace

NetStatBlock::NetStatBlock() noexcept : storage_(NetAllocator()) {
}

NetStatBlock::~NetStatBlock() noexcept {
    ROCKS_ASSERT(!attached_);
}

Result<void> NetStatBlock::TryInitialize(NetStatScope scope) noexcept {
    if (attached_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    const NetStatLayout layout = NetStatRegistry::Layout(scope);
    Array<uint64> storage(NetAllocator());
    if (auto resized = storage.TryResize(layout.cellCount); !resized) {
        return resized;
    }

    storage_ = Move(storage);
    cells_ = storage_.Data();
    cellCount_ = layout.cellCount;
    statCount_ = layout.statCount;
    scope_ = scope;
    Clear();
    return Result<void>::Success();
}

void NetStatBlock::Clear() noexcept {
    for (uint32 index = 0; index < statCount_; ++index) {
        const NetStat& stat = NetStatRegistry::At(index);
        if (stat.Scope() != scope_) {
            continue;
        }

        uint64* cells = cells_ + stat.Cell();
        switch (stat.Kind()) {
        case NetStatKind::Counter:
            StoreCell(cells[0], 0);
            break;
        case NetStatKind::Gauge:
            StoreCell(cells[0], UnsetBits);
            break;
        case NetStatKind::Histogram:
            for (uint32 cell = 0; cell < MinimumCell; ++cell) {
                StoreCell(cells[cell], 0);
            }

            StoreCell(cells[MinimumCell], UnsetBits);
            StoreCell(cells[MaximumCell], UnsetBits);
            break;
        }
    }
}

void NetStatBlock::Take(NetStatBlock& from) noexcept {
    for (uint32 index = 0; index < from.statCount_; ++index) {
        const NetStat& stat = NetStatRegistry::At(index);
        if (stat.Scope() != from.scope_) {
            continue;
        }

        if (stat.Kind() != NetStatKind::Counter) {
            const bool isUsed = stat.Kind() == NetStatKind::Gauge
                                    ? from.HasValue(stat)
                                    : LoadCell(from.cells_[stat.Cell() + MinimumCell]) != UnsetBits;
            if (isUsed) {
                platform::Fatal("NetStatBlock::Take can only take counters");
            }

            continue;
        }

        uint64& cell = from.cells_[stat.Cell()];
        if (const uint64 count = LoadCell(cell); count != 0) {
            Add(stat, count);
            StoreCell(cell, 0);
        }
    }
}

void NetStatBlock::Set(const NetStat& stat, double value) noexcept {
    uint64* cell = CellOf(stat, NetStatKind::Gauge);
    if (cell != nullptr && platform::PlatformMath::IsFinite(value)) {
        StoreReal(*cell, value);
    }
}

void NetStatBlock::Record(const NetStat& stat, double value) noexcept {
    uint64* cells = CellOf(stat, NetStatKind::Histogram);
    if (cells == nullptr || !platform::PlatformMath::IsFinite(value)) {
        return;
    }

    uint64& bucket = cells[NetHistogramBucketOf(value, NetHistogramFirstBound(stat.Unit()))];
    StoreCell(bucket, LoadCell(bucket) + 1);
    StoreReal(cells[SumCell], LoadReal(cells[SumCell]) + value);
    const bool first = LoadCell(cells[MinimumCell]) == UnsetBits;
    if (first || value < LoadReal(cells[MinimumCell])) {
        StoreReal(cells[MinimumCell], value);
    }

    if (first || value > LoadReal(cells[MaximumCell])) {
        StoreReal(cells[MaximumCell], value);
    }
}

uint64 NetStatBlock::Total(const NetStat& stat) const noexcept {
    uint64* cell = FindCell(stat, NetStatKind::Counter);
    return cell == nullptr ? 0 : LoadCell(*cell);
}

double NetStatBlock::Value(const NetStat& stat) const noexcept {
    uint64* cell = FindCell(stat, NetStatKind::Gauge);
    return cell == nullptr ? 0.0 : LoadReal(*cell);
}

bool NetStatBlock::HasValue(const NetStat& stat) const noexcept {
    uint64* cell = FindCell(stat, NetStatKind::Gauge);
    return cell != nullptr && LoadCell(*cell) != UnsetBits;
}

NetHistogram NetStatBlock::Distribution(const NetStat& stat) const noexcept {
    NetHistogram result;
    result.firstBound = NetHistogramFirstBound(stat.Unit());
    uint64* cells = FindCell(stat, NetStatKind::Histogram);
    if (cells == nullptr) {
        return result;
    }

    for (uint32 index = 0; index < NetHistogramBucketCount; ++index) {
        result.buckets[index] = LoadCell(cells[index]);
    }

    result.sum = LoadReal(cells[SumCell]);
    result.minimum = LoadReal(cells[MinimumCell]);
    result.maximum = LoadReal(cells[MaximumCell]);
    return result;
}

uint64* NetStatBlock::RejectMismatch(const NetStat&) const noexcept {
    if (cellCount_ == 0) {
        return nullptr; // 초기화하지 않은 블록은 아무것도 세지 않는다.
    }

    platform::Fatal("NetStatBlock was given a stat of another scope or kind");
}

} // namespace rocks::net
