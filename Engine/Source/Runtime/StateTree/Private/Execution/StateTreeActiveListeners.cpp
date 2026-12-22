#include <Core/Move.h>
#include <Platform/Fatal.h>
#include <StateTree/Execution/StateTreeActiveListeners.h>

namespace rocks {

StateTreeActiveListeners::BroadcastScope::BroadcastScope(
    StateTreeActiveListeners& listeners) noexcept
    : listeners_(listeners) {
    ++listeners_.broadcasting_;
}

StateTreeActiveListeners::BroadcastScope::~BroadcastScope() noexcept {
    --listeners_.broadcasting_;
    if (listeners_.broadcasting_ != 0 || !listeners_.hasRemoved_) {
        return;
    }

    listeners_.hasRemoved_ = false;
    // 소멸하는 캡처가 다른 항목을 풀 수 있으므로 매번 크기를 다시 본다.
    usize index = 0;
    while (index < listeners_.entries_.Size()) {
        if (listeners_.entries_[index]->removed) {
            listeners_.RemoveAt(index);
        } else {
            ++index;
        }
    }
}

StateTreeActiveListeners::~StateTreeActiveListeners() noexcept {
    Clear();
}

Result<void> StateTreeActiveListeners::TryAdd(StateTreeActiveListener listener) noexcept {
    const uint32 tree = listener.tree;
    const StateTreeIndex16 key = listener.listener.index;
    auto entry = UniquePtr<StateTreeActiveListener>::TryMake(allocator_, Move(listener));
    if (!entry) {
        return Result<void>::Failure(entry.Error());
    }

    if (auto pushed = entries_.TryPushBack(Move(entry.Value())); !pushed) {
        return pushed;
    }

    const usize previousCount = entries_.Size() - 1;
    const usize previous = Find(tree, key, previousCount);
    if (previous != previousCount) {
        RemoveAt(previous);
    }

    return Result<void>::Success();
}

void StateTreeActiveListeners::Remove(uint32 tree,
                                      const StateTreeDelegateListener& listener) noexcept {
    const usize index = Find(tree, listener.index, entries_.Size());
    if (index != entries_.Size()) {
        RemoveAt(index);
    }
}

void StateTreeActiveListeners::RemoveState(uint32 stateId) noexcept {
    CheckNotBroadcasting();
    usize index = 0;
    while (index < entries_.Size()) {
        if (entries_[index]->stateId == stateId) {
            RemoveAt(index);
        } else {
            ++index;
        }
    }
}

void StateTreeActiveListeners::RemoveTree(uint32 tree) noexcept {
    usize index = 0;
    while (index < entries_.Size()) {
        if (entries_[index]->tree == tree && !entries_[index]->removed) {
            RemoveAt(index);
        } else {
            ++index;
        }
    }
}

void StateTreeActiveListeners::Clear() noexcept {
    CheckNotBroadcasting();
    while (!entries_.IsEmpty()) {
        RemoveAt(entries_.Size() - 1);
    }

    entries_.Empty();
}

usize StateTreeActiveListeners::Find(uint32 tree, StateTreeIndex16 listener,
                                     usize count) const noexcept {
    for (usize index = 0; index < count; ++index) {
        const StateTreeActiveListener& entry = *entries_[index];
        if (!entry.removed && entry.tree == tree && entry.listener.index == listener) {
            return index;
        }
    }

    return count;
}

void StateTreeActiveListeners::RemoveAt(usize index) noexcept {
    // 실행 중일 수 있는 콜백은 소멸하지 않는다.
    if (broadcasting_ != 0) {
        entries_[index]->removed = true;
        hasRemoved_ = true;
        return;
    }

    // 콜백의 캡처가 소멸하며 목록을 볼 수 있으므로 먼저 목록에서 뺀다.
    const UniquePtr<StateTreeActiveListener> removed = Move(entries_[index]);
    static_cast<void>(entries_.TryRemoveAt(index, 1));
}

void StateTreeActiveListeners::CheckNotBroadcasting() const noexcept {
    if (broadcasting_ != 0) {
        platform::Fatal("StateTree delegate listeners are removed while broadcasting");
    }
}

} // namespace rocks
