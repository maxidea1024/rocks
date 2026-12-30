#include <Core/Move.h>
#include <StateTree/Execution/StateTreeEventQueue.h>

// event 대기열이다(Docs/Design/StateTree 9.5절).
namespace rocks {

Result<void> StateTreeEventQueue::Push(StateTreeSharedEvent event) noexcept {
    if (event.Get() == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (entries_.Size() >= StateTreeMaxQueuedEvents) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    auto pushed = entries_.TryPushBack(Entry{Move(event), lastSequence_ + 1, holds_ != 0});
    if (!pushed) {
        return pushed;
    }

    ++lastSequence_;
    return Result<void>::Success();
}

bool StateTreeEventQueue::Consume(const StateTreeSharedEvent& event) noexcept {
    for (usize index = 0; index < entries_.Size(); ++index) {
        if (entries_[index].event.Get() == event.Get()) {
            // 인자가 이 칸을 가리킬 수도 있으므로 빼고 나서 읽지 않는다.
            static_cast<void>(entries_.TryRemoveAt(index, 1));
            return true;
        }
    }

    return false;
}

void StateTreeEventQueue::FinishProcessing() noexcept {
    usize index = 0;
    while (index < entries_.Size()) {
        if (entries_[index].held) {
            entries_[index].held = false;
            ++index;
        } else {
            static_cast<void>(entries_.TryRemoveAt(index, 1));
        }
    }
}

const StateTreeSharedEvent* StateTreeEventQueue::Next(uint64& sequence,
                                                      uint64 last) const noexcept {
    for (const Entry& entry : entries_) {
        if (entry.sequence > last) {
            return nullptr;
        }

        if (entry.sequence > sequence) {
            sequence = entry.sequence;
            return &entry.event;
        }
    }

    return nullptr;
}

} // namespace rocks
