#include <NetReplication/NetFilterSet.h>

#include <NetBase/NetMemory.h>

namespace rocks::net {

NetFilterSet::NetFilterSet() noexcept : entries_(NetAllocator()) {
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

void NetFilterSet::NoteAsked(uint32 number, uint32 pass, uint32 asked, uint64 elapsedNs) noexcept {
    Entry& entry = entries_[number];
    if (IsTimed(number)) {
        entry.timedAsked = asked;
        entry.timedNs = elapsedNs;
    }

    ++entry.rounds;
    entry.asked += asked;
    entry.askedInPass = (entry.askedPass == pass ? entry.askedInPass : 0) + asked;
    entry.askedPass = pass;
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
