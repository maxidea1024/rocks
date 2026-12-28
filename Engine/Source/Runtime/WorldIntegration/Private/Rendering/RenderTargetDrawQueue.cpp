#include <WorldIntegration/Rendering/RenderTargetDrawQueue.h>

#include <Core/Move.h>
#include <Platform/Atomics.h>

// Docs/Design/RenderTargetTexture 7.4절.
namespace rocks {

namespace {

platform::Atomic<uint64> nextRenderTargetDraw{1};

} // namespace

RenderTargetDrawQueue::RenderTargetDrawQueue(Allocator& allocator) noexcept : entries_(allocator) {
}

uint64 RenderTargetDrawQueue::NextNumber() noexcept {
    return nextRenderTargetDraw.FetchAdd<platform::MemoryOrder::Relaxed>(1);
}

Result<void> RenderTargetDrawQueue::Add(Entry&& entry) noexcept {
    if (LiveCount() >= Capacity) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    return entries_.TryPushBack(Move(entry));
}

bool RenderTargetDrawQueue::Cancel(uint64 number) noexcept {
    for (Entry& entry : entries_) {
        if (entry.number != number) {
            continue;
        }

        entry.isCancelled = true;
        if (entry.state == State::Waiting) {
            Fail(entry, ErrorCode::Cancelled);
        }

        return true;
    }

    return false;
}

bool RenderTargetDrawQueue::CanSend() const noexcept {
    if (isHolding_) {
        return false;
    }

    for (const Entry& entry : entries_) {
        if (entry.state == State::Waiting) {
            return !IsTransfer(entry.kind);
        }
    }

    return false;
}

RenderTargetDrawQueue::Entry* RenderTargetDrawQueue::NextTransfer() noexcept {
    for (Entry& entry : entries_) {
        if (entry.state != State::Finished) {
            return entry.state == State::Waiting && IsTransfer(entry.kind) ? &entry : nullptr;
        }
    }

    return nullptr;
}

void RenderTargetDrawQueue::DropGroup(uint64 group, bool dropsDone) noexcept {
    for (Entry& entry : entries_) {
        if (entry.group != group) {
            continue;
        }

        entry.isCancelled = entry.isCancelled || dropsDone;
        if (entry.state == State::Waiting) {
            Fail(entry, ErrorCode::Cancelled);
        }
    }
}

uint32 RenderTargetDrawQueue::CountGroup(uint64 group) const noexcept {
    uint32 count = 0;
    for (const Entry& entry : entries_) {
        count += entry.group == group ? 1u : 0u;
    }

    return count;
}

void RenderTargetDrawQueue::Load(Entry& entry) noexcept {
    entry.state = State::Loaded;
}

void RenderTargetDrawQueue::Complete(Entry& entry) noexcept {
    entry.state = State::Finished;
    entry.error = ErrorCode::None;
    entry.mayBeWritten = false;
}

void RenderTargetDrawQueue::Fail(Entry& entry, ErrorCode error) noexcept {
    entry.state = State::Finished;
    entry.error = error;
    entry.mayBeWritten = false;
}

void RenderTargetDrawQueue::Commit(bool accepted) noexcept {
    for (Entry& entry : entries_) {
        if (entry.state == State::Loaded) {
            entry.state = accepted ? State::Sent : State::Waiting;
        }
    }
}

bool RenderTargetDrawQueue::Deliver(uint64 number, ErrorCode error, bool isWritten) noexcept {
    for (Entry& entry : entries_) {
        if (entry.number != number || entry.state != State::Sent) {
            continue;
        }

        if (error == ErrorCode::None) {
            entry.state = State::Finished;
            entry.error = ErrorCode::None;
            entry.mayBeWritten = true;
        } else if (error != ErrorCode::NotReady) {
            Fail(entry, error);
            entry.mayBeWritten = isWritten;
        } else {
            // 취소했어도 뒤 번호가 이미 렌더러에서 막혀 있다. 모두 돌아온 뒤 다시 보낸다.
            isHolding_ = true;
            if (entry.isCancelled) {
                Fail(entry, ErrorCode::Cancelled);
            } else {
                entry.state = State::Waiting;
            }
        }

        ResumeIfSettled();
        return true;
    }

    return false;
}

void RenderTargetDrawQueue::LoseSent() noexcept {
    for (Entry& entry : entries_) {
        if (entry.state == State::Sent) {
            entry.state = State::Finished;
            entry.error = ErrorCode::Destroyed;
            entry.mayBeWritten = true;
        }
    }

    ResumeIfSettled();
}

void RenderTargetDrawQueue::FailAll(ErrorCode error) noexcept {
    for (Entry& entry : entries_) {
        if (entry.state != State::Finished) {
            const bool wasSent = entry.state == State::Sent;
            Fail(entry, error);
            entry.mayBeWritten = wasSent;
        }
    }

    ResumeIfSettled();
}

bool RenderTargetDrawQueue::TakeFinished(Entry& out) noexcept {
    for (usize index = 0; index < entries_.Size(); ++index) {
        if (entries_[index].state == State::Finished) {
            out = Move(entries_[index]);
            (void)entries_.TryRemoveAt(index);
            return true;
        }
    }

    return false;
}

const RenderTargetDrawQueue::Entry* RenderTargetDrawQueue::OldestLiveEntry() const noexcept {
    // 번호 순서로 놓여 있다.
    for (const Entry& entry : entries_) {
        if (entry.state != State::Finished) {
            return &entry;
        }
    }

    return nullptr;
}

uint64 RenderTargetDrawQueue::OldestLive() const noexcept {
    const Entry* oldest = OldestLiveEntry();
    return oldest != nullptr ? oldest->number : 0;
}

uint32 RenderTargetDrawQueue::LiveCount() const noexcept {
    return static_cast<uint32>(entries_.Size()) - CountIn(State::Finished);
}

uint32 RenderTargetDrawQueue::CountIn(State state) const noexcept {
    uint32 count = 0;
    for (const Entry& entry : entries_) {
        count += entry.state == state ? 1u : 0u;
    }

    return count;
}

void RenderTargetDrawQueue::ResumeIfSettled() noexcept {
    if (CountIn(State::Sent) == 0) {
        isHolding_ = false;
    }
}

} // namespace rocks
