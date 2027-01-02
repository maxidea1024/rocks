#include <Base/InitializerList.h>
#include <Gameplay/NetEventLedger.h>

namespace rocks {

NetEventLedger::NetEventLedger(Allocator& allocator) noexcept
    : cells_(allocator), deferred_(allocator) {
}

NetEventLedger::Cell* NetEventLedger::Find(uint64 tick) noexcept {
    if (tick == 0 || cells_.IsEmpty()) {
        return nullptr;
    }

    Cell& cell = cells_[tick % TickCount];
    return cell.tick == tick ? &cell : nullptr;
}

bool NetEventLedger::TakeMatch(const Event& event, uint64 tick) noexcept {
    // 오래된 것부터다. 다만 확인된 tick의 것은 제 tick의 것 다음에 본다. 이미 상태에 든 것이라
    // tick에 제 짝이 따로 있을 수 있다.
    const bool followsState = isRepairing_ && tick == stateTick_ + 1;
    const uint64 order[] = {followsState ? tick : tick - 1, followsState ? tick - 1 : tick,
                            tick + 1};
    for (const uint64 at : order) {
        Cell* cell = Find(at);
        for (usize index = 0; cell != nullptr && index < cell->records.Size(); ++index) {
            const Record& record = cell->records[index];
            if (record.state != State::Noted && record.event.object == event.object &&
                record.event.key == event.key) {
                (void)cell->records.TryRemoveAt(index, 1);
                return true;
            }
        }
    }

    return false;
}

bool NetEventLedger::Once(ObjectHandle object, uint64 tick, NetEventKey key) noexcept {
    if (cells_.IsEmpty()) {
        Allocator& allocator = cells_.GetAllocator();
        if (!cells_.TryReserve(TickCount)) {
            return true;
        }

        while (cells_.Size() < TickCount) {
            (void)cells_.TryEmplaceBack(allocator);
        }
    }

    Cell& cell = cells_[tick % TickCount];
    if (cell.tick != tick) {
        cell.tick = tick;
        cell.records.Clear();
    }

    const Event event{.object = object, .key = key};
    for (const Record& record : cell.records) {
        if (record.state == State::Noted && record.event.object == object &&
            record.event.key == key) {
            return false;
        }
    }

    const bool isKnown = (isRepairing_ || hasMissing_) && TakeMatch(event, tick);
    (void)cell.records.TryPushBack({.event = event, .isNew = isRepairing_ && !isKnown});
    return !isKnown;
}

bool NetEventLedger::TryDefer(ObjectHandle object, Delegate<void()>& function) noexcept {
    if (!isRepairing_ || !deferred_.TryReserve(deferred_.Size() + 1)) {
        return false;
    }

    (void)deferred_.TryPushBack({.object = object, .function = Move(function)});
    return true;
}

void NetEventLedger::BeginRepair(uint64 stateTick) noexcept {
    isRepairing_ = true;
    stateTick_ = stateTick;
    deferred_.Clear();
    for (Cell& cell : cells_) {
        if (cell.tick < stateTick) {
            continue;
        }

        for (Record& record : cell.records) {
            record.state = record.state == State::Noted ? State::Old : record.state;
        }
    }
}

void NetEventLedger::NoteRerun(ObjectHandle object, uint64 tick) noexcept {
    Cell* cell = isRepairing_ ? Find(tick) : nullptr;
    if (cell == nullptr) {
        return;
    }

    for (Record& record : cell->records) {
        if (record.state == State::Old && record.event.object == object) {
            record.state = State::Missing;
        }
    }
}

void NetEventLedger::EndRepair(bool hasRerun) noexcept {
    isRepairing_ = false;
    hasMissing_ = false;
    for (Cell& cell : cells_) {
        // 상태의 tick과 그다음 것은 서버에서 한 tick 먼저 일어나 상태에 들어 있을 수 있다.
        const bool canMiss = hasRerun && cell.tick > stateTick_ + 1;
        for (usize index = cell.records.Size(); index-- != 0;) {
            Record& record = cell.records[index];
            if (record.isNew && !hasRerun) {
                (void)cell.records.TryRemoveAt(index, 1);
                continue;
            }

            record.isNew = false;
            if (record.state == State::Old || !canMiss) {
                record.state = State::Noted;
            }

            hasMissing_ = hasMissing_ || record.state == State::Missing;
        }
    }

    if (!hasRerun) {
        deferred_.Clear();
    }
}

bool NetEventLedger::TakeCancelled(uint64 beforeTick, Event& out) noexcept {
    if (!hasMissing_) {
        return false;
    }

    Cell* oldest = nullptr;
    usize found = 0;
    bool hasLater = false;
    for (Cell& cell : cells_) {
        for (usize index = 0; index < cell.records.Size(); ++index) {
            if (cell.records[index].state != State::Missing) {
                continue;
            }

            if (cell.tick >= beforeTick) {
                hasLater = true;
            } else if (oldest == nullptr || cell.tick < oldest->tick) {
                oldest = &cell;
                found = index;
            }

            break;
        }
    }

    if (oldest == nullptr) {
        hasMissing_ = hasLater;
        return false;
    }

    out = oldest->records[found].event;
    (void)oldest->records.TryRemoveAt(found, 1);
    return true;
}

Array<NetEventLedger::Deferred> NetEventLedger::TakeDeferred() noexcept {
    return Move(deferred_);
}

void NetEventLedger::Clear() noexcept {
    cells_.Clear();
    deferred_.Clear();
    isRepairing_ = false;
    hasMissing_ = false;
}

} // namespace rocks
