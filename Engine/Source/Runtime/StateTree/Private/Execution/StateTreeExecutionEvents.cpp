#include "StateTreeExecutionCore.h"
#include "../StateTreeLog.h"

#include <Core/Move.h>
#include <StateTree/Execution/StateTreeExecutionContext.h>
#include <StateTree/Execution/StateTreeObjectAccess.h>
#include <StateTree/StateTreeEvent.generated.h>
#include <StateTree/StateTreeInstanceData.h>
#include <Tags/TagDictionary.h>

// event 보내기와 판정이다(UE SendEvent·DoesEventMatchDesc·GetTriggerTransitionEvent·
// GetStateEventsToProcess — Docs/Design/StateTree 9장).
namespace rocks {

bool StateTreeExecutionContext::SendEvent(tags::Tag tag, InstancedStruct<> payload,
                                          Name origin) noexcept {
    const StateTreeTemplate* templ = data_.Template();
    if (templ == nullptr) {
        Log::Warning(LogStateTree, "State Tree execution context has no template");
        return false;
    }

    if (tag.id == Guid{} && payload.IsEmpty()) {
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) an event with an invalid tag and payload has been sent, "
                   "this is not allowed",
                   templ->AssetName());
        return false;
    }

    // 가득이면 event를 만들지 않는다.
    if (data_.Root().events_.Size() >= StateTreeMaxQueuedEvents) {
        Log::Error(LogStateTree, "State Tree ({Asset}) too many events sent, dropping event {Tag}",
                   templ->AssetName(), tag.id);
        return false;
    }

    StateTreeEvent event;
    event.tag = tag;
    event.payload = Move(payload);
    event.origin = origin;
    // 이 실행이 먼저 끝나도 대기열에 남으므로 대기열을 가진 쪽의 allocator다.
    StateTreeInstanceData& root = data_.Root();
    auto made = SharedPtr<StateTreeEvent>::TryMake(root.allocator_, Move(event));
    Result<void> pushed =
        made ? root.events_.Push(Move(made.Value())) : Result<void>::Failure(made.Error());
    if (!pushed) {
        Log::Error(LogStateTree, "State Tree ({Asset}) event {Tag} can't be sent: {Code}",
                   templ->AssetName(), tag.id, ErrorCodeName(pushed.Error()));
        return false;
    }

    if (StateTreeDebugEnabled && root.debugObserver_ != nullptr) {
        // 방금 넣은 것이다(대기열의 마지막).
        const uint64 last = root.events_.LastSequence();
        uint64 sequence = last - 1;
        const StateTreeEvent& sent = **root.events_.Next(sequence, last);
        if (core_ != nullptr) {
            core_->ReportEvent(StateTreeDebugEventKind::EventSent, sent);
        } else {
            StateTreeExecutionCore(*this).ReportEvent(StateTreeDebugEventKind::EventSent, sent);
        }
    }

    root.WakeFor(StateTreeTickReason::Event);
    return true;
}

bool StateTreeExecutionContext::ConsumeEvent(const StateTreeSharedEvent& event) noexcept {
    return core_ != nullptr ? core_->ConsumeEvent(event)
                            : StateTreeExecutionCore(*this).ConsumeEvent(event);
}

uint64 StateTreeExecutionContext::LastEventSequence() const noexcept {
    return data_.Root().events_.LastSequence();
}

StateTreeSharedEvent StateTreeExecutionContext::NextEvent(uint64& sequence,
                                                          uint64 last) const noexcept {
    const StateTreeSharedEvent* event = data_.Root().events_.Next(sequence, last);
    return event != nullptr ? *event : nullptr;
}

bool StateTreeExecutionCore::CheckTagDictionary(const StateTreeTemplate& templ) const noexcept {
    if (!templ.NeedsTagDictionary() || context_.tags_ != nullptr) {
        return true;
    }

    Log::Error(LogStateTree, "State Tree ({Asset}) needs a tag dictionary to match tags ({Code})",
               templ.AssetName(), ErrorCodeName(ErrorCode::NotReady));
    return false;
}

bool StateTreeExecutionCore::CheckRequirements(const StateTreeTemplate& templ) const noexcept {
    if (!CheckTagDictionary(templ)) {
        return false;
    }

    if (!templ.NeedsObjectAccess()) {
        return true;
    }

    if (context_.objects_ == nullptr) {
        Log::Error(LogStateTree, "State Tree ({Asset}) needs object access ({Code})",
                   templ.AssetName(), ErrorCodeName(ErrorCode::NotReady));
        return false;
    }

    for (const StateTreeObjectService& service : templ.ObjectServices()) {
        if (context_.objects_->FindServiceByKey(service.key) == nullptr) {
            Log::Error(LogStateTree,
                       "State Tree ({Asset}) needs {Service} from its object access ({Code})",
                       templ.AssetName(), service.name, ErrorCodeName(ErrorCode::NotReady));
            return false;
        }
    }

    return true;
}

bool StateTreeExecutionCore::CheckOpenTrees() const noexcept {
    if (!state_.hasFrame) {
        return true;
    }

    for (const UniquePtr<StateTreeInstanceTree>& tree : data_.trees_) {
        if (!CheckRequirements(*tree->templ)) {
            return false;
        }
    }

    return true;
}

bool StateTreeExecutionCore::EventMatches(const StateTreeEvent& event,
                                          const StateTreeCompactEventDesc& desc) const noexcept {
    if (desc.tag.id != Guid{} && event.tag != desc.tag) {
        if (event.tag.id == Guid{}) {
            return false;
        }

        // 태그가 있는 서술은 Start·Tick과 에셋 부르기가 사전을 확인했다(CheckRequirements).
        const tags::TagDictionary& dictionary = *context_.tags_;
        if (!dictionary.Matches(dictionary.FindById(event.tag.id),
                                dictionary.FindById(desc.tag.id))) {
            return false;
        }
    }

    return desc.payloadType == TypeId{} ||
           (!event.payload.IsEmpty() && event.payload.Type().IsA(desc.payloadType));
}

StateTreeExecutionCore::EventCandidates
StateTreeExecutionCore::QueuedEvents(const StateTreeCompactEventDesc& desc) const noexcept {
    EventCandidates candidates;
    candidates.desc = &desc;
    candidates.last = data_.Root().events_.LastSequence();
    return candidates;
}

StateTreeExecutionCore::EventCandidates
StateTreeExecutionCore::StateEvents(const SelectArgs& args, StateTreeStateHandle handle,
                                    bool isTarget) const noexcept {
    const StateTreeCompactState& state = StateOf(handle);
    if (!state.hasRequiredEvent) {
        return EventCandidates::Single(nullptr);
    }

    // 자식 걷기도 경로 끝이라 isTarget이다. 요청의 event는 요청한 대상만 쓴다(UE 7213).
    if (isTarget && handle == args.target && tree_->id == args.targetTree &&
        args.event.Get() != nullptr && EventMatches(*args.event, state.requiredEventToEnter)) {
        return EventCandidates::Single(args.event);
    }

    EventCandidates candidates = QueuedEvents(state.requiredEventToEnter);
    // 선행 조건을 보지 않는 조상은 맞는 event가 없어도 event 없이 이어 간다(9.7절 3).
    candidates.hasSingle = !isTarget && !state.checkPrerequisitesWhenActivatingChildDirectly;
    return candidates;
}

bool StateTreeExecutionCore::NextEvent(EventCandidates& candidates,
                                       StateTreeSharedEvent& event) const noexcept {
    if (candidates.desc != nullptr) {
        while (const StateTreeSharedEvent* queued =
                   data_.Root().events_.Next(candidates.sequence, candidates.last)) {
            if (EventMatches(**queued, *candidates.desc)) {
                candidates.hasSingle = false;
                event = *queued;
                return true;
            }
        }
    }

    if (!candidates.hasSingle) {
        return false;
    }

    candidates.hasSingle = false;
    event = Move(candidates.single);
    return true;
}

bool StateTreeExecutionCore::TestTransitionConditions(StateTreeStateHandle owner,
                                                      const StateTreeCompactTransition& transition,
                                                      const StateTreeSharedEvent& event) noexcept {
    StateTreeSharedEvent previous = Move(transitionEvent_);
    transitionEvent_ = event;
    const bool passed = TestConditions(owner, transition.conditionsBegin, transition.conditionsNum,
                                       StateTreeDebugPhase::TransitionConditions);
    transitionEvent_ = Move(previous);
    return passed;
}

bool StateTreeExecutionCore::KeepDroppedEvents(const StateTreeSelectionResult& selection,
                                               const StateTreeSelectionResult& followed) noexcept {
    for (uint32 index = 0; index < selection.states.Num(); ++index) {
        const StateTreeActiveState& state = selection.states[index];
        const StateTreeSharedEvent& event = selection.events[index];
        if (event.Get() == nullptr || !StateAt(selection.states, index).consumeEventOnSelect ||
            followed.states.Contains(state.id)) {
            continue;
        }

        auto added = droppedEvents_.TryPushBack(event);
        if (!added) {
            // SRD26: 임시 매개변수 자리와 같은 처리다(8.6절).
            Log::Error(LogStateTree,
                       "State Tree ({Asset}) state ({State}) event can't be kept: {Code}",
                       templ_->AssetName(), StateNameAt(selection.states, index),
                       ErrorCodeName(added.Error()));
            RequestStop(StateTreeRunStatus::Failed);
            return false;
        }
    }

    return true;
}

void StateTreeExecutionCore::ConsumeSelectedEvents(
    const StateTreeSelectionResult& selection) noexcept {
    for (uint32 index = 0; index < selection.states.Num(); ++index) {
        const StateTreeSharedEvent& event = selection.events[index];
        if (event.Get() != nullptr && StateAt(selection.states, index).consumeEventOnSelect) {
            static_cast<void>(ConsumeEvent(event));
        }
    }

    for (const StateTreeSharedEvent& event : droppedEvents_) {
        static_cast<void>(ConsumeEvent(event));
    }

    droppedEvents_.Empty();
}

const StateTreeEvent*
StateTreeExecutionCore::FindStateEvent(StateTreeStateHandle state) const noexcept {
    const StateTreeActiveStates& active = state_.activeStates;
    uint32 activeIndex = active.Num();
    bool selecting = false;
    if (selection_ != nullptr) {
        const uint32 index = selection_->states.IndexOf(state, tree_->id);
        if (index != selection_->states.Num()) {
            if (selection_->events[index].Get() != nullptr) {
                return selection_->events[index].Get();
            }

            // 그대로 남는 상태만 활성 칸을 본다(같은 상태의 옛 instance 것은 보지 않는다).
            activeIndex = active.IndexOfReverse(selection_->states[index].id);
            selecting = true;
        }
    }

    if (!selecting && !IsInNewFrame(state)) {
        activeIndex = active.IndexOf(state, tree_->id);
    }

    return activeIndex < active.Num() ? state_.stateEvents[activeIndex].Get() : nullptr;
}

} // namespace rocks
