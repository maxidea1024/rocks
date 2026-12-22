#include "StateTreeExecutionCore.h"
#include "../StateTreeLog.h"

#include <Core/Move.h>
#include <StateTree/Runtime/StateTreeRuntimeTask.h>
#include <StateTree/StateTreeCompletionDispatcher.h>
#include <StateTree/StateTreeDelegateDispatcher.h>

// delegate다(UE BroadcastDelegate·BindDelegate·MarkDelegateAsBroadcasted·
// BroadcastTaskCompletionDispatchers — Docs/Design/StateTree 9.12절).
namespace rocks {

namespace {

// task 결과가 completion binding의 종류에 맞는지다(Stopped는 Fails다 — UE
// GetTaskCompletionDispatcher).
bool StateTreeCompletionMatches(StateTreeTaskCompletionCondition condition,
                                StateTreeTaskStatus status) noexcept {
    switch (condition) {
    case StateTreeTaskCompletionCondition::Succeeds:
        return status == StateTreeTaskStatus::Succeeded;
    case StateTreeTaskCompletionCondition::Fails:
        return status == StateTreeTaskStatus::Failed || status == StateTreeTaskStatus::Stopped;
    case StateTreeTaskCompletionCondition::Completes:
        return true;
    default:
        return false;
    }
}

} // namespace

// ---- 문맥

Result<void> StateTreeExecutionContext::BindDelegate(const StateTreeDelegateListener& listener,
                                                     StateTreeDelegateCallback callback) noexcept {
    StateTreeExecutionCore* const core = CallbackCore();
    if (core == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 이어지지 않은 listener는 불릴 일이 없다.
    return listener.IsBound() ? core->BindDelegate(listener, Move(callback))
                              : Result<void>::Success();
}

void StateTreeExecutionContext::UnbindDelegate(const StateTreeDelegateListener& listener) noexcept {
    // 노드 콜백 밖이면 첫 tree의 것이다.
    const StateTreeExecutionCore* const core = CallbackCore();
    if (listener.IsBound() && !data_.trees_.IsEmpty()) {
        data_.listeners_.Remove(core != nullptr ? core->CurrentTreeId() : data_.trees_[0]->id,
                                listener);
    }
}

void StateTreeExecutionContext::BroadcastDelegate(
    const StateTreeDelegateDispatcher& dispatcher) noexcept {
    StateTreeExecutionCore* const core = CallbackCore();
    if (core == nullptr) {
        ReportOutsideCallback("BroadcastDelegate");
        return;
    }

    if (dispatcher.IsBound()) {
        core->BroadcastDelegate(dispatcher.index);
    }
}

void StateTreeExecutionContext::ReportOutsideCallback(StringView function) const noexcept {
    const StateTreeTemplate* const templ = data_.Template();
    Log::Error(LogStateTree, "State Tree ({Asset}) {Function} was called outside a node callback",
               templ != nullptr ? templ->AssetName() : StringView("None"), function);
}

// ---- 실행기

StateTreeExecutionCore::ProcessBroadcastsScope::ProcessBroadcastsScope(
    StateTreeInstanceData& data) noexcept
    : data_(data) {
    data_.processingBroadcasts_ = data_.broadcasts_.Size();
}

StateTreeExecutionCore::ProcessBroadcastsScope::~ProcessBroadcastsScope() noexcept {
    // 판정하는 동안 새로 알린 것은 남긴다(다음 판정이 본다).
    if (data_.processingBroadcasts_ != 0) {
        static_cast<void>(data_.broadcasts_.TryRemoveAt(0, data_.processingBroadcasts_));
        data_.processingBroadcasts_ = 0;
    }
}

Result<void> StateTreeExecutionCore::BindDelegate(const StateTreeDelegateListener& listener,
                                                  StateTreeDelegateCallback callback) noexcept {
    StateTreeActiveListener entry;
    entry.listener = listener;
    entry.callback = Move(callback);
    entry.tree = CurrentTreeId();
    entry.stateId = state_.activeStates.IdOf(context_.currentState_, CurrentTreeId());
    entry.node = StateTreeIndex16{context_.currentNode_->NodeIndex()};
    return data_.listeners_.TryAdd(Move(entry));
}

void StateTreeExecutionCore::BroadcastDelegate(StateTreeIndex16 dispatcher) noexcept {
    CallListeners(dispatcher);
    MarkBroadcast(dispatcher);
}

void StateTreeExecutionCore::CallListeners(StateTreeIndex16 dispatcher) noexcept {
    StateTreeActiveListeners& listeners = data_.listeners_;
    const StateTreeActiveListeners::BroadcastScope broadcasting(listeners);
    const StateTreeActiveStates& active = state_.activeStates;
    // 콜백이 새로 묶은 것은 이번에 부르지 않는다.
    const usize count = listeners.Size();
    for (usize index = 0; index < count; ++index) {
        StateTreeActiveListener& entry = listeners.At(index);
        if (entry.removed || entry.tree != tree_->id || entry.listener.dispatcher != dispatcher) {
            continue;
        }

        StateTreeStateHandle state;
        StateTreeIndex16 entered = tree_->activeNodeIndex;
        if (entry.stateId != 0) {
            const uint32 activeIndex = active.IndexOfReverse(entry.stateId);
            if (activeIndex >= active.Num()) {
                continue;
            }

            state = active[activeIndex].state;
            entered = FrameOf(activeIndex).activeNodeIndex;
        }

        if (!HasEntered(entered, entry.node.value)) {
            continue;
        }

        CallNode(state, templ_->Node(entry.node.value), [&]() noexcept {
            context_.afterEvaluation_ = true;
            static_cast<void>(entry.callback.ExecuteIfBound(context_));
        });
    }
}

void StateTreeExecutionCore::MarkBroadcast(StateTreeIndex16 dispatcher) noexcept {
    Array<StateTreeBroadcast>& broadcasts = data_.broadcasts_;
    const StateTreeBroadcast broadcast{tree_->id, dispatcher};
    for (usize index = data_.processingBroadcasts_; index < broadcasts.Size(); ++index) {
        if (broadcasts[index] == broadcast) {
            return;
        }
    }

    const Span<const StateTreeCompactTransition> transitions = templ_->Transitions();
    const StateTreeActiveStates& active = state_.activeStates;
    for (uint32 index = 0; index < active.Num(); ++index) {
        // dispatcher는 자기 tree의 전환만 듣는다.
        if (active.TreeOf(index) != tree_->id) {
            continue;
        }

        const StateTreeCompactState& state = StateOf(active[index].state);
        if (!state.hasDelegateTriggerTransitions) {
            continue;
        }

        for (uint32 offset = 0; offset < state.transitionsNum; ++offset) {
            const StateTreeCompactTransition& transition =
                transitions[static_cast<uint32>(state.transitionsBegin) + offset];
            if (transition.transitionEnabled && transition.requiredDelegate == dispatcher) {
                // 실행 tree를 만들 때 자리를 잡아 두었으므로 실패하지 않는다.
                static_cast<void>(broadcasts.TryPushBack(broadcast));
                data_.WakeFor(StateTreeTickReason::Delegate);
                return;
            }
        }
    }
}

bool StateTreeExecutionCore::HasBroadcasts() const noexcept {
    return data_.broadcasts_.Size() > data_.processingBroadcasts_;
}

bool StateTreeExecutionCore::IsProcessingBroadcast(StateTreeIndex16 dispatcher) const noexcept {
    for (usize index = 0; index < data_.processingBroadcasts_; ++index) {
        if (data_.broadcasts_[index] == StateTreeBroadcast{tree_->id, dispatcher}) {
            return true;
        }
    }

    return false;
}

void StateTreeExecutionCore::BroadcastCompletion(const StateTreeRuntimeTask& task,
                                                 StateTreeTaskStatus previous,
                                                 StateTreeTaskStatus status) noexcept {
    if (!task.HasCompletionDispatcher() || previous == status ||
        status == StateTreeTaskStatus::Running) {
        return;
    }

    for (const StateTreeCompletionDispatcher& entry : templ_->CompletionDispatchers()) {
        if (entry.node.value == task.NodeIndex() &&
            StateTreeCompletionMatches(entry.condition, status)) {
            BroadcastDelegate(entry.dispatcher);
        }
    }
}

} // namespace rocks
