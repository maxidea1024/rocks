#include "StateTreeExecutionCore.h"
#include "../StateTreeLog.h"

#include <Core/Move.h>
#include <StateTree/StateTreeCompactTransition.h>

// 전환 지연이다(UE TickUpdateTasksInternal의 남은 시간·TriggerTransitions의 지연 판정 —
// Docs/Design/StateTree 9.11절). 판정 중에는 칸을 더하기만 하고, 지우는 것은 판정 끝과 상태
// 나가기뿐이다.
namespace rocks {

void StateTreeExecutionCore::AdvanceDelayedTransitions(float deltaTime) noexcept {
    for (StateTreeDelayedTransition& delayed : data_.delayedTransitions_) {
        delayed.timeLeft -= deltaTime;
    }
}

void StateTreeExecutionCore::MarkExpiredTransitions() noexcept {
    for (StateTreeDelayedTransition& delayed : data_.delayedTransitions_) {
        delayed.expired = delayed.timeLeft <= 0.0f;
    }
}

void StateTreeExecutionCore::RemoveExpiredTransitions() noexcept {
    Array<StateTreeDelayedTransition>& delays = data_.delayedTransitions_;
    for (usize index = delays.Size(); index != 0; --index) {
        if (delays[index - 1].expired) {
            static_cast<void>(delays.TryRemoveAt(index - 1, 1));
        }
    }
}

void StateTreeExecutionCore::RemoveDelayedTransitionsOf(uint32 stateId) noexcept {
    Array<StateTreeDelayedTransition>& delays = data_.delayedTransitions_;
    for (usize index = delays.Size(); index != 0; --index) {
        if (delays[index - 1].stateId == stateId) {
            static_cast<void>(delays.TryRemoveAt(index - 1, 1));
        }
    }
}

bool StateTreeExecutionCore::HasExpiredTransition(uint32 stateId) const noexcept {
    for (const StateTreeDelayedTransition& delayed : data_.delayedTransitions_) {
        if (delayed.expired && delayed.stateId == stateId) {
            return true;
        }
    }

    return false;
}

bool StateTreeExecutionCore::RequestExpiredTransition(const StateTreeActiveState& source,
                                                      StateTreeIndex16 transitionIndex) noexcept {
    const StateTreeCompactTransition& transition = templ_->Transitions()[transitionIndex.value];
    for (usize index = 0; index < data_.delayedTransitions_.Size(); ++index) {
        const StateTreeDelayedTransition& delayed = data_.delayedTransitions_[index];
        if (!delayed.expired || delayed.stateId != source.id ||
            delayed.transition != transitionIndex) {
            continue;
        }

        const StateTreeSharedEvent event = delayed.event;
        Log::Debug(LogStateTree, "Passed delayed transition from '{State}' -> '{Target}'",
                   StateNameOf(source.state), StateNameOf(transition.state));
        if (RequestTransition(source.id, transition.state, transition.priority, transition.fallback,
                              transition.changeTypeTargetStateRule, event)) {
            ReportRequest(source.state, transitionIndex);
            if (event.Get() != nullptr && transition.consumeEventOnSelect) {
                static_cast<void>(ConsumeEvent(event));
            }

            return true;
        }
    }

    return false;
}

bool StateTreeExecutionCore::DelayTransition(const StateTreeActiveState& source,
                                             StateTreeIndex16 transitionIndex,
                                             const StateTreeSharedEvent& event) noexcept {
    Array<StateTreeDelayedTransition>& delays = data_.delayedTransitions_;
    for (const StateTreeDelayedTransition& delayed : delays) {
        if (!delayed.expired && delayed.stateId == source.id &&
            delayed.transition == transitionIndex && delayed.event.Get() == event.Get()) {
            return true;
        }
    }

    const StateTreeCompactTransition& transition = templ_->Transitions()[transitionIndex.value];
    const float seconds = transition.delay.Draw(state_.random);
    if (seconds <= 0.0f) {
        return false;
    }

    auto added =
        delays.TryPushBack(StateTreeDelayedTransition{source.id, transitionIndex, seconds, event});
    if (!added) {
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) delayed transition from '{State}' can't be stored: {Code}",
                   templ_->AssetName(), StateNameOf(source.state), ErrorCodeName(added.Error()));
        return true;
    }

    Log::Debug(LogStateTree, "Delayed transition triggered from '{State}' -> '{Target}' {Seconds}s",
               StateNameOf(source.state), StateNameOf(transition.state), seconds);
    return true;
}

} // namespace rocks
