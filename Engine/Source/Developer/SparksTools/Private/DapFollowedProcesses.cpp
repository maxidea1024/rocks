#include "DapFollowedProcesses.h"

#include <Core/Move.h>

namespace rocks::sparks::tools::detail {

Result<void> DapFollowedProcesses::AddOwn(uint32 process) noexcept {
    Entry entry;
    entry.process = process;
    entry.settled = true;
    return entries_.TryPushBack(entry);
}

Result<void> DapFollowedProcesses::Look(Array<DebugProcess>& list, uint64 now,
                                        Array<DapFollowStep>& steps) noexcept {
    ForgetEnded(list);
    for (DebugProcess& process : list) {
        Entry* entry = Find(process.id);
        if (!process.problem.IsEmpty()) {
            if (entry != nullptr && process.debugged) {
                entry->settled = true;
            }

            // 모르는 process는 붙을 수 있게 되면 그때 처음 본 것으로 친다.
            continue;
        }

        if (entry == nullptr) {
            Entry added;
            added.process = process.id;
            if (auto pushed = entries_.TryPushBack(added); !pushed) {
                return pushed;
            }

            entry = &entries_[entries_.Size() - 1];
        } else if (entry->settled || now < entry->retryAt) {
            continue;
        }

        DapFollowStep step(list.GetAllocator());
        step.process = Move(process);
        if (entry->tries == MaxTries) {
            step.gaveUp = true;
            entry->settled = true;
        } else {
            entry->retryAt = now + (RetryNanoseconds << entry->tries);
            ++entry->tries;
        }

        if (auto pushed = steps.TryPushBack(Move(step)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

DapFollowedProcesses::Entry* DapFollowedProcesses::Find(uint32 process) noexcept {
    for (Entry& entry : entries_) {
        if (entry.process == process) {
            return &entry;
        }
    }

    return nullptr;
}

void DapFollowedProcesses::ForgetEnded(const Array<DebugProcess>& list) noexcept {
    // 번호를 물려받은 새 process에 붙을 수 있어야 한다.
    for (usize at = entries_.Size(); at > 0; --at) {
        Entry& entry = entries_[at - 1];
        bool listed = false;
        for (const DebugProcess& process : list) {
            listed = listed || process.id == entry.process;
        }

        entry.missed = listed ? 0 : entry.missed + 1;
        if (entry.missed >= MaxMissed) {
            // 지우기는 할당하지 않고 범위도 맞으므로 실패하지 않는다.
            static_cast<void>(entries_.TryRemoveAt(at - 1, 1));
        }
    }
}

} // namespace rocks::sparks::tools::detail
