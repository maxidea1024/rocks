#include <NetReplication/NetFilterSet.h>

#include <NetBase/NetMemory.h>
#include <NetReplication/NetCapacity.h>

namespace rocks::net {

NetFilterSet::NetFilterSet() noexcept : entries_(NetAllocator()), tallies_(NetAllocator()) {
}

NetFilterSet::Tallies::Tallies() noexcept : items(NetAllocator()) {
}

uint32 NetFilterSet::Find(Name name) const noexcept {
    for (uint32 number = 1; number < entries_.Size(); ++number) {
        if (entries_[number].name == name) {
            return number;
        }
    }

    return 0;
}

Result<uint32> NetFilterSet::TryIntern(Name name) noexcept {
    if (const uint32 found = Find(name); found != 0) {
        return Result<uint32>::Success(found);
    }

    const usize count = entries_.IsEmpty() ? 2 : entries_.Size() + 1;
    if (auto reserved = TryReserveWorkers(1); !reserved) {
        return Result<uint32>::Failure(reserved.Error());
    }

    // 여기서 늘고 entries_가 늘지 못하면 남는 자리는 다음에 쓴다.
    for (UniquePtr<Tallies>& tallies : tallies_) {
        if (auto grown = NetTryGrowTo(tallies->items, count); !grown) {
            return Result<uint32>::Failure(grown.Error());
        }
    }

    if (auto grown = entries_.TryResize(count); !grown) {
        return Result<uint32>::Failure(grown.Error());
    }

    entries_[count - 1].name = name;
    return Result<uint32>::Success(static_cast<uint32>(count - 1));
}

Result<uint32> NetFilterSet::TryAdd(Name name, const NetFilter& filter) noexcept {
    const uint32 slices = filter.SlicePasses();
    if (name.IsNone() || slices == 0 || slices > NetMaxSlicePasses) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    auto number = TryIntern(name);
    if (!number) {
        return number;
    }

    Entry& entry = entries_[number.Value()];
    if (entry.filter != nullptr) {
        return Result<uint32>::Failure(ErrorCode::AlreadyExists);
    }

    // 같은 이름을 앞에 쓰던 필터의 수는 남기지 않는다.
    entry = Entry{.name = entry.name,
                  .filter = &filter,
                  .slicePasses = slices,
                  .usesLeaveDelay = filter.UsesLeaveDelay()};
    return number;
}

Result<void> NetFilterSet::TryReserveWorkers(uint32 workers) noexcept {
    while (tallies_.Size() < workers) {
        auto made = UniquePtr<Tallies>::TryMake(NetAllocator());
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        if (auto grown = NetTryGrowTo(made.Value()->items, entries_.Size()); !grown) {
            return grown;
        }

        if (auto added = tallies_.TryPushBack(Move(made.Value())); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

void NetFilterSet::FinishPass(uint32 pass) noexcept {
    for (uint32 number = 1; number < entries_.Size(); ++number) {
        Tally sum;
        for (UniquePtr<Tallies>& tallies : tallies_) {
            Tally& tally = tallies->items[number];
            sum.asked += tally.asked;
            sum.timedAsked += tally.timedAsked;
            sum.timedNs += tally.timedNs;
            tally = Tally{};
        }

        if (sum.asked == 0) {
            continue;
        }

        Entry& entry = entries_[number];
        entry.asked += sum.asked;
        entry.askedInPass = sum.asked;
        entry.askedPass = pass;
        if (sum.timedAsked != 0) {
            entry.timedAsked = sum.timedAsked;
            entry.timedNs = sum.timedNs;
        }
    }
}

uint32 NetFilterSet::Remove(Name name) noexcept {
    const uint32 number = Find(name);
    if (number == 0 || entries_[number].filter == nullptr) {
        return 0;
    }

    entries_[number].filter = nullptr;
    return number;
}

} // namespace rocks::net
