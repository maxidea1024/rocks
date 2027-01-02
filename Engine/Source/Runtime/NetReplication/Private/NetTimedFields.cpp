#include "NetTimedFields.h"

#include <NetBase/NetMemory.h>

namespace rocks::net {

NetTimedFields::Line::Line() noexcept : steps(NetAllocator()) {
}

NetTimedFields::NetTimedFields() noexcept : byState_(NetAllocator()) {
}

NetTimedFields::Kept NetTimedFields::Keep(NetStateRef ref, uint32 field, uint32 owner, uint32 tick,
                                          NetComparedValue&& shown) noexcept {
    auto lines = byState_.FindOrAdd(StateKey(ref), Array<Line>(NetAllocator()));
    if (!lines) {
        return Kept::No;
    }

    Array<Line>& found = *lines.Value().value;
    const Kept kept = KeepIn(found, field, owner, tick, Move(shown));
    if (found.IsEmpty()) {
        (void)byState_.Erase(StateKey(ref));
    }

    return kept;
}

NetTimedFields::Kept NetTimedFields::KeepIn(Array<Line>& lines, uint32 field, uint32 owner,
                                            uint32 tick, NetComparedValue&& shown) noexcept {
    for (Line& line : lines) {
        if (line.field != field) {
            continue;
        }

        // 같은 tick의 것이 또 왔다. 앞에 온 것은 보일 일이 없다.
        if (line.steps[line.steps.Size() - 1].until >= tick) {
            return Kept::Waiting;
        }

        const bool isFull = line.steps.Size() == MaxSteps;
        if (isFull) {
            (void)line.steps.TryRemoveAt(0);
        }

        if (!line.steps.TryPushBack(Step{.until = tick, .value = Move(shown)})) {
            return Kept::No;
        }

        return isFull ? Kept::Skipped : Kept::Waiting;
    }

    Line line;
    line.field = field;
    line.owner = owner;
    if (!line.steps.TryPushBack(Step{.until = tick, .value = Move(shown)}) ||
        !lines.TryPushBack(Move(line))) {
        return Kept::No;
    }

    return Kept::Waiting;
}

const NetComparedValue* NetTimedFields::Find(NetStateRef ref, uint32 field) const noexcept {
    if (const Array<Line>* lines = byState_.Find(StateKey(ref)); lines != nullptr) {
        for (const Line& line : *lines) {
            if (line.field == field) {
                return &line.steps[0].value;
            }
        }
    }

    return nullptr;
}

void NetTimedFields::Remove(NetStateRef ref, uint32 field) noexcept {
    Array<Line>* lines = byState_.Find(StateKey(ref));
    for (usize at = 0; lines != nullptr && at < lines->Size(); ++at) {
        if ((*lines)[at].field == field) {
            (void)lines->TryRemoveAtSwap(at);
            break;
        }
    }

    if (lines != nullptr && lines->IsEmpty()) {
        (void)byState_.Erase(StateKey(ref));
    }
}

void NetTimedFields::RemoveState(NetStateRef ref) noexcept {
    (void)byState_.Erase(StateKey(ref));
}

void NetTimedFields::RemoveEmpty() noexcept {
    (void)byState_.EraseIf(
        [](const StateKey&, const Array<Line>& lines) noexcept { return lines.IsEmpty(); });
}

} // namespace rocks::net
