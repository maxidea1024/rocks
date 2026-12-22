#include "StateTreeCompletionViews.h"
#include "StateTreeExecutionCore.h"

#include <StateTree/Execution/StateTreeTickScheduler.h>

// 일정 tick이다(UE GetNextScheduledTick·AddScheduledTickRequest·ScheduleNextTick —
// Docs/Design/StateTree 9.13절).
namespace rocks {

namespace {

// 둘 가운데 먼저 도는 때다(둘 다 After이거나 Sleep이다). 같으면 first다.
StateTreeScheduledTick StateTreeSoonerTick(const StateTreeScheduledTick& first,
                                           const StateTreeScheduledTick& second) noexcept {
    if (first.IsSleep()) {
        return second;
    }

    return !second.IsSleep() && second.Seconds() < first.Seconds() ? second : first;
}

} // namespace

StateTreeScheduledTick StateTreeExecutionContext::NextScheduledTick() const noexcept {
    const StateTreeTemplate* const templ = data_.Template();
    const StateTreeExecutionState& state = data_.ExecutionState();
    if (templ == nullptr || state.treeRunStatus != StateTreeRunStatus::Running) {
        return StateTreeScheduledTick::Sleeping();
    }

    if (state.requestedStop != StateTreeRunStatus::Unset) {
        return StateTreeScheduledTick::NextFrame(StateTreeTickReason::StopRequest);
    }

    if (!templ->IsScheduledTickAllowed()) {
        return StateTreeScheduledTick::EveryFrame(StateTreeTickReason::Forced);
    }

    // 대기열을 비우는 것은 그 주인이다. host가 있는 실행은 event 때문에 깨지 않는다 — 주인이
    // 깨면 함께 돈다.
    const bool hasEvents = data_.host_ == nullptr && data_.events_.HasEvents();
    const bool hasBroadcasts = data_.broadcasts_.Size() != 0;
    bool wantsTasks = false;
    bool wantsTransitions = false;
    bool hasCustomRate = false;
    float customRate = 0.0f;
    uint32 enabledTasks = 0;
    // 들어가기·나가기 도중에 끝난 다른 task는 hasPendingCompletedState에 남지 않는다(EnterState가
    // 자기 결과로 덮는다). 다음 Tick이 볼 완료 칸을 직접 본다.
    bool hasCompleted = state.hasPendingCompletedState;
    for (const UniquePtr<StateTreeInstanceTree>& tree : data_.trees_) {
        const StateTreeTemplate& source = *tree->templ;
        wantsTasks = wantsTasks || source.CachedRequestGlobalTick() ||
                     (hasEvents && source.CachedRequestGlobalTickOnlyOnEvents());
        hasCompleted = hasCompleted || StateTreeGlobalTasksView(*tree).IsCompleted();
    }

    for (uint32 index = 0; index < state.activeStates.Num(); ++index) {
        const StateTreeTemplate& source = *data_.FindTree(state.activeStates.TreeOf(index))->templ;
        const StateTreeCompactState& compact =
            source.States()[state.activeStates[index].state.index];
        StateTreeExecutionFrame& frame = data_.frames_[state.activeStates.FrameOf(index)];
        enabledTasks += compact.enabledTasksNum;
        hasCompleted = hasCompleted || StateTreeStateTasksView(frame, compact).IsCompleted();
        if (compact.hasCustomTickRate) {
            customRate = hasCustomRate && customRate < compact.customTickRate
                             ? customRate
                             : compact.customTickRate;
            hasCustomRate = true;
        }

        wantsTasks = wantsTasks || compact.cachedRequestTick ||
                     (hasEvents && compact.cachedRequestTickOnlyOnEvents);
        wantsTransitions = wantsTransitions || compact.hasTickTriggerTransitions ||
                           (hasEvents && compact.hasEventTriggerTransitions) ||
                           (hasBroadcasts && compact.hasDelegateTriggerTransitions);
    }

    // 정한 간격이 하나라도 있으면 다른 상태의 Tick 바람보다 앞선다(UE와 같다).
    StateTreeScheduledTick soonest;
    if (hasCustomRate) {
        if (customRate <= 0.0f) {
            return StateTreeScheduledTick::EveryFrame(StateTreeTickReason::StateCustomTickRate);
        }

        soonest =
            StateTreeScheduledTick::After(customRate, StateTreeTickReason::StateCustomTickRate);
    } else if (wantsTasks) {
        return StateTreeScheduledTick::EveryFrame(StateTreeTickReason::TaskTicking);
    } else if (wantsTransitions) {
        return StateTreeScheduledTick::EveryFrame(StateTreeTickReason::TransitionTicking);
    }

    const StateTreeScheduledTick requested = data_.scheduledTickRequests_.Best();
    if (requested.IsEveryFrame() || requested.IsNextFrame()) {
        return requested;
    }

    if (state.pendingRequestCount != 0) {
        return StateTreeScheduledTick::NextFrame(StateTreeTickReason::TransitionRequest);
    }

    if (hasEvents) {
        return StateTreeScheduledTick::NextFrame(StateTreeTickReason::Event);
    }

    if (hasBroadcasts) {
        return StateTreeScheduledTick::NextFrame(StateTreeTickReason::Delegate);
    }

    // 켜진 task가 없으면 Tick이 마지막 상태를 끝낸다(4.10절 3) — 자면 그 상태에 갇힌다.
    if (hasCompleted || (enabledTasks == 0 && !hasCustomRate)) {
        return StateTreeScheduledTick::NextFrame(StateTreeTickReason::CompletedState);
    }

    soonest = StateTreeSoonerTick(soonest, requested);
    for (const StateTreeDelayedTransition& delayed : data_.delayedTransitions_) {
        const StateTreeScheduledTick tick =
            StateTreeScheduledTick::After(delayed.timeLeft, StateTreeTickReason::DelayedTransition);
        if (tick.IsNextFrame()) {
            return tick;
        }

        soonest = StateTreeSoonerTick(soonest, tick);
    }

    return soonest;
}

Result<StateTreeScheduledTickHandle>
StateTreeExecutionContext::AddScheduledTickRequest(StateTreeScheduledTick tick) noexcept {
    if (!data_.ExecutionState().hasFrame) {
        return Result<StateTreeScheduledTickHandle>::Failure(ErrorCode::NotReady);
    }

    const StateTreeScheduledTick previous = data_.scheduledTickRequests_.Best();
    auto added = data_.scheduledTickRequests_.Add(tick);
    WakeForScheduledTick(previous);
    return added;
}

bool StateTreeExecutionContext::UpdateScheduledTickRequest(StateTreeScheduledTickHandle handle,
                                                           StateTreeScheduledTick tick) noexcept {
    const StateTreeScheduledTick previous = data_.scheduledTickRequests_.Best();
    const bool updated = data_.scheduledTickRequests_.Update(handle, tick);
    WakeForScheduledTick(previous);
    return updated;
}

bool StateTreeExecutionContext::RemoveScheduledTickRequest(
    StateTreeScheduledTickHandle handle) noexcept {
    const StateTreeScheduledTick previous = data_.scheduledTickRequests_.Best();
    const bool removed = data_.scheduledTickRequests_.Remove(handle);
    WakeForScheduledTick(previous);
    return removed;
}

void StateTreeExecutionContext::WakeForScheduledTick(
    const StateTreeScheduledTick& previous) noexcept {
    if (data_.scheduledTickRequests_.Best() != previous) {
        data_.WakeFor(StateTreeTickReason::ScheduledTickRequest);
    }
}

void StateTreeInstanceData::WakeFor(StateTreeTickReason reason) noexcept {
    // 갱신 중이면 가진 쪽이 갱신 뒤에 NextScheduledTick을 묻는다. 일정 tick을 허락하지 않는
    // 스키마의 tree는 늘 frame마다 돈다.
    const bool updating = state_.phase != StateTreeUpdatePhase::Unset &&
                          state_.phase != StateTreeUpdatePhase::External;
    if (tickScheduler_ == nullptr || updating ||
        state_.treeRunStatus != StateTreeRunStatus::Running ||
        !template_->IsScheduledTickAllowed()) {
        return;
    }

    tickScheduler_->ScheduleNextTick(reason);
}

} // namespace rocks
