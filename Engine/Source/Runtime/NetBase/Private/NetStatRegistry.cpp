#include <NetBase/NetStatRegistry.h>

#include <Core/Assert.h>
#include <Core/Text/StringBuilder.h>
#include <NetBase/NetStatBlock.h>
#include <Platform/Sync.h>
#include <TraceCapture/TraceCounter.h>

namespace rocks::net {
namespace {

constexpr StringView NamePrefix("net.");
constexpr StringView RolePrefixes[NetStatRoleCount] = {"net.sv.", "net.cl."};
constexpr StringView HighSuffix(".p95");
// 역할 마디("sv.")와 접미사, NUL이 더 들어간다.
constexpr usize TraceNameBytes = NetStatMaxNameBytes + 8;

// 통계 하나의 Trace 카운터다. 이름과 카운터가 정적 수명이어야 하므로 표 안에 둔다.
struct TraceSlot {
    char name[TraceNameBytes];
    alignas(TraceCounter) unsigned char counter[sizeof(TraceCounter)];

    TraceCounter& Counter() noexcept {
        return *platform::Launder(reinterpret_cast<TraceCounter*>(counter));
    }
};

struct RegistryEntry {
    NetStat* stat;
    TraceSlot value[NetStatRoleCount];
    TraceSlot high[NetStatRoleCount];
};

struct RegistryState {
    platform::Mutex mutex;
    platform::Atomic<uint32> count{0};
    uint32 cells[NetStatScopeCount]; // mutex가 지킨다
    RegistryEntry entries[NetStatRegistryCapacity];
};

constinit RegistryState registryState{};

uint32 CellsOf(NetStatKind kind) noexcept {
    return kind == NetStatKind::Histogram ? NetStatHistogramCells : 1;
}

TraceCounterUnit TraceUnitOf(NetStatUnit unit) noexcept {
    switch (unit) {
    case NetStatUnit::Bytes:
        return TraceCounterUnit::Bytes;
    case NetStatUnit::Percent:
        return TraceCounterUnit::Percent;
    default:
        return TraceCounterUnit::Count;
    }
}

void BuildTraceSlot(TraceSlot& slot, const NetStat& stat, NetStatRole role, StringView suffix,
                    TraceCounterKind kind) noexcept {
    const StringView name(stat.Name());
    FixedStringBuilder text(Span<char>(slot.name, TraceNameBytes));
    text.Append(RolePrefixes[static_cast<usize>(role)])
        .Append(name.SliceBytes(NamePrefix.ByteCount(), name.ByteCount() - NamePrefix.ByteCount()))
        .Append(suffix);
    ROCKS_ASSERT(text.Status().IsOk() && !text.Truncated());
    InitializeAt<TraceCounter>(slot.counter, slot.name, kind, TraceUnitOf(stat.Unit()));
}

} // namespace

Result<void> NetStatRegistry::TryRegister(Span<NetStat* const> stats) noexcept {
    platform::LockGuard guard(registryState.mutex);
    const uint32 count = registryState.count.Load<platform::MemoryOrder::Relaxed>();
    usize added = 0;
    for (usize index = 0; index < stats.Size(); ++index) {
        const NetStat* stat = stats[index];
        if (stat == nullptr) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (stat->Index() != NetStatUnregistered) {
            continue;
        }

        const StringView name(stat->Name());
        for (uint32 other = 0; other < count; ++other) {
            if (StringView(registryState.entries[other].stat->Name()) == name) {
                return Result<void>::Failure(ErrorCode::AlreadyExists);
            }
        }

        for (usize other = 0; other < index; ++other) {
            if (StringView(stats[other]->Name()) == name) {
                return Result<void>::Failure(ErrorCode::AlreadyExists);
            }
        }

        ++added;
    }

    if (added > NetStatRegistryCapacity - count) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    uint32 next = count;
    for (NetStat* stat : stats) {
        if (stat->Index() != NetStatUnregistered) {
            continue;
        }

        RegistryEntry& entry = registryState.entries[next];
        entry.stat = stat;
        const TraceCounterKind kind = stat->Kind() == NetStatKind::Counter
                                          ? TraceCounterKind::Integer
                                          : TraceCounterKind::Float;
        for (usize role = 0; role < NetStatRoleCount; ++role) {
            BuildTraceSlot(entry.value[role], *stat, static_cast<NetStatRole>(role), "", kind);
            BuildTraceSlot(entry.high[role], *stat, static_cast<NetStatRole>(role), HighSuffix,
                           kind);
        }

        uint32& cells = registryState.cells[static_cast<usize>(stat->Scope())];
        const uint32 cell = cells;
        stat->cell_.Store<platform::MemoryOrder::Relaxed>(cell);
        stat->index_.Store<platform::MemoryOrder::Relaxed>(next);
        cells += CellsOf(stat->Kind());
        ++next;
    }

    registryState.count.Store<platform::MemoryOrder::Release>(next);
    return Result<void>::Success();
}

uint32 NetStatRegistry::Count() noexcept {
    return registryState.count.Load<platform::MemoryOrder::Acquire>();
}

const NetStat& NetStatRegistry::At(uint32 index) noexcept {
    ROCKS_ASSERT(index < Count());
    return *registryState.entries[index].stat;
}

const NetStat* NetStatRegistry::Find(StringView name) noexcept {
    const uint32 count = Count();
    for (uint32 index = 0; index < count; ++index) {
        const NetStat& stat = *registryState.entries[index].stat;
        if (StringView(stat.Name()) == name) {
            return &stat;
        }
    }

    return nullptr;
}

NetStatLayout NetStatRegistry::Layout(NetStatScope scope) noexcept {
    platform::LockGuard guard(registryState.mutex);
    return NetStatLayout{Count(), registryState.cells[static_cast<usize>(scope)]};
}

TraceCounter& NetStatRegistry::ValueTrace(uint32 index, NetStatRole role) noexcept {
    ROCKS_ASSERT(index < Count());
    return registryState.entries[index].value[static_cast<usize>(role)].Counter();
}

TraceCounter& NetStatRegistry::HighTrace(uint32 index, NetStatRole role) noexcept {
    ROCKS_ASSERT(index < Count());
    return registryState.entries[index].high[static_cast<usize>(role)].Counter();
}

} // namespace rocks::net
