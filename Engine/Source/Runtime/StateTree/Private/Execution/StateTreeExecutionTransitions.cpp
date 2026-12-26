#include "StateTreeExecutionCore.h"
#include "../StateTreeLog.h"

#include <Core/Move.h>
#include <Platform/Fatal.h>
#include <StateTree/Execution/StateTreeExecutionTypes.h>
#include <StateTree/Runtime/StateTreeRuntimeTask.h>

// 전환 판정과 요청이다(UE TriggerTransitions·RequestTransitionInternal — Docs/Design/StateTree
// 4.11절). 문맥 요청과 대기열은 StateTreeExecutionRequests.cpp(5장), event 후보는
// StateTreeExecutionEvents.cpp(9장), 지연은 StateTreeExecutionDelays.cpp(9.11절), delegate는
// StateTreeExecutionDelegates.cpp(9.12절)다.
namespace rocks {

namespace {

// 처리기 수 상한이다(활성 상태마다 task 묶음 + 상태 하나, 실행 tree마다 전역 task 묶음. tree는
// frame보다 많을 수 없다).
constexpr uint32 StateTreeMaxTransitionHandlers =
    StateTreeMaxActivePathStates * (StateTreeMaxTasksPerGroup + 1) +
    StateTreeMaxActiveFrames * StateTreeMaxTasksPerGroup;

// 활성 경로 번호는 처리기의 uint8에 든다.
static_assert(StateTreeMaxActivePathStates <= 0xFF,
              "active path indices fit in a transition handler");

} // namespace

bool StateTreeExecutionCore::TriggerTransitions() noexcept {
    // 5.4절 2: 판정 함수 전체 동안 문맥 요청을 바로 처리한다(UE FAllowDirectTransitionsScope 5748).
    const AllowDirectTransitionsScope direct{allowDirectTransitions_, allowDirectTransitions_};
    allowDirectTransitions_ = true;
    const ProcessEventsScope events(data_);
    const ProcessBroadcastsScope broadcasts(data_);

    request_ = StateTreeRequestedTransition{};
    if (!state_.hasFrame) {
        return false;
    }

    const StateTreeDebugPhaseScope phase(*this, StateTreeDebugPhase::TriggerTransitions);

    // 4.11절 1 뒤: 판정 밖에서 넣은 요청(5.4절 4).
    ConsumePendingRequests();
    uint32 pathEnd = state_.activeStates.Num();
    do {
        EvaluateTransitions(pathEnd);
    } while (CompleteLinkedState(pathEnd));

    // 4.11절 7: 무효(None) 대상 요청은 낮은 전환을 가리기만 한다.
    if (request_.valid && !request_.transition.targetState.IsValid()) {
        request_ = StateTreeRequestedTransition{};
    }

    return request_.valid;
}

bool StateTreeExecutionCore::CompleteLinkedState(uint32& pathEnd) noexcept {
    const StateTreeActiveStates& active = state_.activeStates;
    if (!request_.valid || !request_.transition.targetState.IsCompletionState()) {
        return false;
    }

    // 소스 상태가 없는 요청(전역 task)은 그 tree의 첫 frame의 것이다.
    const uint32 source = active.IndexOfReverse(request_.transition.sourceStateId);
    const bool hasSource = source < active.Num();
    const uint32 frame = hasSource ? active.FrameOf(source) : active.FirstFrameOf(request_.tree);
    if (frame == 0) {
        return false;
    }

    // 연결 상태는 늘 앞 frame의 마지막 상태다.
    const uint32 linked = active.Frames()[frame].statesBegin - 1u;
    const StateTreeRunStatus status = StateTreeCompletionStatusOf(request_.transition.targetState);
    Log::Debug(LogStateTree, "Completed subtree of state '{State}' from state '{Source}': {Status}",
               StateNameAt(active, linked),
               hasSource ? StateNameAt(active, source) : StringView("(global)"),
               StateTreeRunStatusName(status));
    StateTasksStatus(linked).SetCompletionStatus(StateTreeToTaskStatus(status));
    state_.hasPendingCompletedState = true;
    state_.lastTickStatus = status;
    request_ = StateTreeRequestedTransition{};
    pathEnd = linked + 1;
    return true;
}

void StateTreeExecutionCore::EvaluateTransitions(uint32 pathEnd) noexcept {
    const StateTreeActiveStates& active = state_.activeStates;
    MarkExpiredTransitions();

    // 9.6절: 요청을 소비한 뒤에 읽는다. 전환 task가 뒤에 보낼 event는 전환 task가 있는 상태를 늘
    // 넣으므로 놓치지 않는다.
    const bool hasEvents = data_.Root().events_.HasEvents();

    // 4.11절 2: 처리기를 잎에서 뿌리로, 실행 tree마다 끝에 전역 task를 모은다.
    TransitionHandler handlers[StateTreeMaxTransitionHandlers];
    uint32 handlerCount = 0;
    // 컴파일 상한으로 넘칠 수 없는 고정 칸이다 — 넘치면 내부 오류다.
    auto addHandler = [&](const TransitionHandler& handler) noexcept {
        if (handlerCount == StateTreeMaxTransitionHandlers) {
            platform::Fatal("StateTree transition handler list is full");
        }

        handlers[handlerCount] = handler;
        ++handlerCount;
    };
    auto addTasks = [&](StateTreeIndex16 entered, uint32 begin, uint32 count,
                        uint8 activeIndex) noexcept {
        for (uint32 nodeIndex = begin + count; nodeIndex > begin; --nodeIndex) {
            if (!HasEntered(entered, nodeIndex - 1)) {
                continue;
            }

            const StateTreeRuntimeTask& task = TaskAt(nodeIndex - 1);
            if (task.TaskEnabled() && task.ShouldAffectTransitions()) {
                addHandler(TransitionHandler{StateTreeIndex16{static_cast<uint16>(nodeIndex - 1)},
                                             activeIndex, task.TransitionHandlingPriority()});
            }
        }
    };

    auto addGlobalTasks = [&](uint8 activeIndex) noexcept {
        if (templ_->HasGlobalTransitionTasks()) {
            addTasks(tree_->activeNodeIndex, templ_->GlobalTasksBegin(), templ_->GlobalTasksNum(),
                     activeIndex);
        }
    };

    for (uint32 index = pathEnd; index != 0; --index) {
        const TreeScope tree(*this, active.TreeOf(index - 1));
        const StateTreeCompactState& state = StateOf(active[index - 1].state);
        const uint8 activeIndex = static_cast<uint8>(index - 1);
        if (state.hasTransitionTasks) {
            addTasks(FrameOf(index - 1).activeNodeIndex, state.tasksBegin, state.tasksNum,
                     activeIndex);
        }

        if (state.hasTickTriggerTransitions || state.hasTransitionTasks ||
            (hasEvents && state.hasEventTriggerTransitions) ||
            (data_.processingBroadcasts_ != 0 && state.hasDelegateTriggerTransitions) ||
            HasExpiredTransition(active[index - 1].id)) {
            addHandler(TransitionHandler{StateTreeIndex16{}, activeIndex,
                                         StateTreeTransitionPriority::Normal});
        }

        // 부른 tree의 전역은 그 tree의 첫 상태 뒤다(10.10절).
        if (index != 1 && active.BeginsTree(index - 1)) {
            addGlobalTasks(activeIndex);
        }
    }

    addGlobalTasks(0);

    // 4.11절 3: 우선순위 높은 것부터 안정 정렬(같으면 모은 순서 — Array::Sort는 안정이 아니다).
    for (uint32 index = 1; index < handlerCount; ++index) {
        const TransitionHandler moving = handlers[index];
        uint32 at = index;
        while (at != 0 && handlers[at - 1].priority < moving.priority) {
            handlers[at] = handlers[at - 1];
            --at;
        }

        handlers[at] = moving;
    }

    // 4.11절 4.
    for (uint32 index = 0; index < handlerCount; ++index) {
        const TransitionHandler& handler = handlers[index];
        // 활성 상태가 아직 없으면 첫 tree의 전역 task뿐이다.
        const TreeScope tree(*this,
                             active.IsEmpty() ? tree_->id : active.TreeOf(handler.activeIndex));
        if (handler.task.IsValid()) {
            const StateTreeRuntimeTask& task = TaskAt(handler.task.value);
            Log::Trace(LogStateTree, "{Indent}TriggerTransitions: '{Node}'",
                       Indent(handler.activeIndex + 1u), task.NodeName());
            const StateTreeStateHandle owner = IsGlobalTask(handler.task.value)
                                                   ? StateTreeStateHandle::Invalid()
                                                   : active[handler.activeIndex].state;
            static_cast<void>(CopyInputs(task));
            ReportNode(StateTreeDebugEventKind::Task, StateTreeDebugEventType::Evaluating, owner,
                       handler.task.value, StateTreeRunStatus::Running);
            CallNode(owner, task, [&]() noexcept { task.TriggerTransitions(context_); });
        } else {
            TriggerStateTransitions(handler.activeIndex);
        }
    }

    // 4.11절 6.
    if (!request_.valid &&
        (state_.lastTickStatus != StateTreeRunStatus::Running || state_.hasPendingCompletedState)) {
        TriggerCompletionTransitions();
    }

    RemoveExpiredTransitions();
}

void StateTreeExecutionCore::TriggerStateTransitions(uint32 activeIndex) noexcept {
    const StateTreeActiveState source = state_.activeStates[activeIndex];
    const StateTreeCompactState& state = StateOf(source.state);
    const Span<const StateTreeCompactTransition> transitions = templ_->Transitions();
    const StateTreeDebugPhaseScope phase(*this, StateTreeDebugPhase::TriggerTransitions,
                                         source.state);
    for (uint32 offset = 0; offset < state.transitionsNum; ++offset) {
        const StateTreeIndex16 transitionIndex{
            static_cast<uint16>(static_cast<uint32>(state.transitionsBegin) + offset)};
        const StateTreeCompactTransition& transition = transitions[transitionIndex.value];
        if (!transition.transitionEnabled) {
            continue;
        }

        if (request_.valid && transition.priority <= request_.transition.priority) {
            continue;
        }

        if (StateTreeTriggerHasAny(transition.trigger,
                                   StateTreeTransitionTrigger::OnStateCompleted)) {
            continue;
        }

        const bool onEvent = transition.trigger == StateTreeTransitionTrigger::OnEvent;
        const bool onDelegate = transition.trigger == StateTreeTransitionTrigger::OnDelegate;
        if (!onEvent && !onDelegate && transition.trigger != StateTreeTransitionTrigger::OnTick) {
            continue;
        }

        // 9.11절: 시간이 다 된 것을 먼저 본다. 요청이 모두 실패하면 보통 판정으로 이어 간다.
        const bool delays = !transition.delay.IsEmpty();
        if (delays && RequestExpiredTransition(source, transitionIndex)) {
            continue;
        }

        if (onDelegate && !IsProcessingBroadcast(transition.requiredDelegate)) {
            continue;
        }

        // OnEvent는 맞는 event마다 시도하고 처음 성공한 event를 쓴다(9.6절). 요청이 성공해도 다음
        // 전환으로 간다 — 같은 상태 뒤쪽의 더 높은 우선순위가 바꾼다.
        EventCandidates candidates =
            onEvent ? QueuedEvents(transition.requiredEvent) : EventCandidates::Single(nullptr);
        StateTreeSharedEvent event;
        while (NextEvent(candidates, event)) {
            ReportTransition(StateTreeDebugEventType::Evaluating, source.state, transitionIndex,
                             transition.state, transition.priority);
            if (!TestTransitionConditions(source.state, transition, event) ||
                (delays && DelayTransition(source, transitionIndex, event)) ||
                !RequestTransition(source.id, transition.state, transition.priority,
                                   transition.fallback, transition.changeTypeTargetStateRule,
                                   event)) {
                continue;
            }

            ReportRequest(source.state, transitionIndex);
            if (onEvent && transition.consumeEventOnSelect) {
                static_cast<void>(ConsumeEvent(event));
            }

            break;
        }
    }
}

void StateTreeExecutionCore::TriggerCompletionTransitions() noexcept {
    const StateTreeTaskStatus global = GlobalTasksStatus().CompletionStatus();
    if (global != StateTreeTaskStatus::Running) {
        RequestStop(StateTreeToRunStatus(global));
        return;
    }

    // 뿌리부터 보아 완료된 첫 상태를 찾는다. 갱신 밖에서 끝난 부른 tree의 전역도 이때 연결 상태로
    // 옮긴다.
    CompleteCallers();
    const StateTreeActiveStates& active = state_.activeStates;
    uint32 completedIndex = active.Num();
    StateTreeTaskStatus completed = StateTreeTaskStatus::Running;
    for (uint32 index = 0; index < active.Num(); ++index) {
        const StateTreeTaskStatus status = StateTasksStatus(index).CompletionStatus();
        if (status != StateTreeTaskStatus::Running) {
            completedIndex = index;
            completed = status;
            break;
        }
    }

    // 완료된 상태가 없으면 아무것도 하지 않는다(4.11절 6).
    if (completedIndex == active.Num()) {
        return;
    }

    const bool succeeded = completed == StateTreeTaskStatus::Succeeded;
    const bool failed = completed == StateTreeTaskStatus::Failed;
    const bool stopped = completed == StateTreeTaskStatus::Stopped;
    const StateTreeTransitionTrigger trigger = succeeded
                                                   ? StateTreeTransitionTrigger::OnStateSucceeded
                                                   : StateTreeTransitionTrigger::OnStateFailed;
    for (uint32 index = completedIndex + 1; index != 0 && !request_.valid; --index) {
        const StateTreeActiveState source = active[index - 1];
        const TreeScope tree(*this, active.TreeOf(index - 1));
        const StateTreeCompactState& state = StateOf(source.state);
        const Span<const StateTreeCompactTransition> transitions = templ_->Transitions();
        const bool hasCompletionTransitions = state.hasCompletedTriggerTransitions ||
                                              (succeeded && state.hasSucceededTriggerTransitions) ||
                                              (failed && state.hasFailedTriggerTransitions);
        if (!hasCompletionTransitions) {
            continue;
        }

        const StateTreeDebugPhaseScope phase(*this, StateTreeDebugPhase::TriggerTransitions,
                                             source.state);
        for (uint32 offset = 0; offset < state.transitionsNum; ++offset) {
            const StateTreeIndex16 transitionIndex{
                static_cast<uint16>(static_cast<uint32>(state.transitionsBegin) + offset)};
            const StateTreeCompactTransition& transition = transitions[transitionIndex.value];
            if (!transition.transitionEnabled) {
                continue;
            }

            const bool accepted =
                !stopped ? StateTreeTriggerHasAny(transition.trigger, trigger)
                         : transition.trigger == StateTreeTransitionTrigger::OnStateCompleted;
            if (!accepted) {
                continue;
            }

            ReportTransition(StateTreeDebugEventType::Evaluating, source.state, transitionIndex,
                             transition.state, transition.priority);
            if (TestConditions(source.state, transition.conditionsBegin, transition.conditionsNum,
                               StateTreeDebugPhase::TransitionConditions) &&
                RequestTransition(source.id, transition.state, StateTreeTransitionPriority::Normal,
                                  transition.fallback, transition.changeTypeTargetStateRule)) {
                ReportRequest(source.state, transitionIndex);
                break;
            }
        }
    }

    if (request_.valid) {
        return;
    }

    // 완료 전환이 없으면 뿌리로 되돌린다(UE 6303–6330).
    Log::Debug(LogStateTree, "Could not trigger completion transition, jump back to root state.");
    if (!RequestTransition(active[0].id, StateTreeStateHandle::Root(),
                           StateTreeTransitionPriority::Normal, StateTreeSelectionFallback::None,
                           StateTreeTransitionChangeTypeRules::Default)) {
        Log::Warning(LogStateTree,
                     "State Tree ({Asset}) failed to select the root state. Stopping the tree with "
                     "failure.",
                     templ_->AssetName());
        RequestStop(StateTreeRunStatus::Failed);
        return;
    }

    ReportRequest(active[0].state, StateTreeIndex16{});
}

bool StateTreeExecutionCore::RequestTransition(uint32 sourceStateId, StateTreeStateHandle target,
                                               StateTreeTransitionPriority priority,
                                               StateTreeSelectionFallback fallback,
                                               StateTreeTransitionChangeTypeRules rule,
                                               const StateTreeSharedEvent& event) noexcept {
    // 낮거나 같은 우선순위는 건너뛴다.
    if (request_.valid && request_.transition.priority >= priority) {
        return false;
    }

    const StateTreeActiveStates& active = state_.activeStates;
    StateTreeTransitionResult transition;
    transition.sourceStateId = sourceStateId;
    transition.targetState = target;
    transition.currentRunStatus = state_.lastTickStatus;
    transition.changeType = StateTreeStateChangeType::Changed;
    transition.priority = priority;

    if (target.IsCompletionState()) {
        SetRequest(transition, nullptr);
        Log::Debug(LogStateTree, "Transition on state '{State}' -> state '{Target}'",
                   active.IsEmpty() ? StateNameOf(StateTreeStateHandle::Invalid())
                                    : StateNameAt(active, active.Num() - 1),
                   StateNameOf(target));
        return true;
    }

    if (!target.IsValid()) {
        // None 대상은 아무것도 하지 않지만 낮은 전환을 가린다.
        SetRequest(transition, nullptr);
        return true;
    }

    // 소스 경로: 소스 상태까지(소스 없는 요청은 지금 tree의 첫 상태까지 — UE SelectState).
    StateTreeStateHandle sourceHandle;
    const uint32 firstFrame = active.FirstFrameOf(tree_->id);
    uint32 sourceCount =
        firstFrame < active.Frames().Size() ? active.Frames()[firstFrame].statesBegin + 1u : 0u;
    if (sourceStateId != 0) {
        const uint32 found = active.IndexOfReverse(sourceStateId);
        if (found == active.Num()) {
            return false;
        }

        sourceCount = found + 1;
        sourceHandle = active[found].state;
    }

    SelectArgs args{active};
    args.sourceCount = sourceCount;
    args.targetTree = tree_->id;
    args.target = target;
    args.fallback = fallback;
    args.rules = StateTreeRulesForTransition(templ_->StateSelectionRules(), rule);
    args.event = event;
    StateTreeSelectionResult selection;
    if (!SelectState(args, selection)) {
        return false;
    }

    Log::Debug(LogStateTree,
               "Transition request. Source: '{State}'. Target: '{Target}'. Selected: '{Selected}'",
               StateNameOf(sourceHandle), StateNameOf(target),
               StateNameAt(selection.states, selection.states.Num() - 1));
    // 뒤에 더 높은 우선순위 요청이 덮어도 뺀 event는 돌아오지 않는다(9.6절 — UE와 같다).
    ConsumeSelectedEvents(selection);
    SetRequest(transition, &selection);
    return true;
}

void StateTreeExecutionCore::SetRequest(const StateTreeTransitionResult& transition,
                                        StateTreeSelectionResult* selection) noexcept {
    const StateTreeSelectionResult displaced = Move(request_.selection);
    request_ = StateTreeRequestedTransition{};
    request_.valid = true;
    request_.tree = tree_->id;
    request_.transition = transition;
    if (selection != nullptr) {
        request_.selection = Move(*selection);
    }

    // 밀려난 선택과 따라가며 버린 선택만 쓰던 실행 tree다. 멈추는 전역 노드가 유지되는 상태의 값이
    // 아니라 밀려난 선택의 임시 자리를 보게 한다(UE CurrentlyProcessedTemporaryStorage).
    const SelectionScope scope{selection_, selection_};
    if (displaced.states.Num() != 0) {
        selection_ = &displaced;
    }

    CloseUnusedTrees(selection != nullptr ? &request_.selection : nullptr);
}

} // namespace rocks
