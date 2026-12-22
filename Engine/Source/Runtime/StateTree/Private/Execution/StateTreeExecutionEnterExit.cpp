#include "StateTreeExecutionCore.h"
#include "../StateTreeLog.h"

#include <Core/Move.h>
#include <Platform/Fatal.h>
#include <StateTree/Execution/StateTreeExecutionTypes.h>
#include <StateTree/Runtime/StateTreeRuntimeEvaluator.h>
#include <StateTree/Runtime/StateTreeRuntimeTask.h>

// 들어가기·나가기·상태 완료와 전역 노드 시작·멈춤이다(UE EnterState·ExitState·StateCompleted·
// StartGlobalsForFrameInternal·StopGlobalsForFrameInternal — Docs/Design/StateTree 4.9·4.10절).
namespace rocks {

namespace {

// 로그 경로 글 버퍼 크기다.
constexpr usize StateTreeEnterExitPathTextBytes = 256;

// activeNodeIndex 다음 번호다(무효면 0 — 아무것도 들어가지 않았다).
uint32 StateTreeEnteredEnd(StateTreeIndex16 activeNodeIndex) noexcept {
    return activeNodeIndex.IsValid() ? static_cast<uint32>(activeNodeIndex.value) + 1 : 0;
}

// 번호 하나 앞이다(0 앞은 무효).
StateTreeIndex16 StateTreeNodeBefore(uint32 nodeIndex) noexcept {
    return nodeIndex == 0 ? StateTreeIndex16{}
                          : StateTreeIndex16{static_cast<uint16>(nodeIndex - 1)};
}

} // namespace

StateTreeRunStatus
StateTreeExecutionCore::EnterState(const StateTreeSelectionResult& selection,
                                   StateTreeTransitionResult transition) noexcept {
    if (!state_.hasFrame) {
        return StateTreeRunStatus::Failed;
    }

    StateTreeExecutionFrame& frame = state_.frame;
    if (selection.newRoot) {
        // SRD22: 다른 맨 위 뿌리는 frame 뿌리만 바꾸고 전역은 둔다.
        frame.rootState = selection.rootState;
    }

    // UE 3705: Start의 frame은 들어가기에서야 활성 목록에 오른다(그 전 요청은 frame 없음 —
    // 5.4절 3).
    frame.listed = true;

    ++state_.stateChangeCount;
    if (Log::IsEnabled(LogLevel::Debug, LogStateTree)) {
        char storage[StateTreeEnterExitPathTextBytes];
        FixedStringBuilder path{Span<char>(storage)};
        AppendPath(path, selection.states.View());
        Log::Debug(LogStateTree, "Enter state '{Path}' ({Count})", path.View(),
                   state_.stateChangeCount);
    }

    StateTreeRunStatus result = StateTreeRunStatus::Running;
    // 나가기가 전역을 Sustained로 멈췄으면 첫 상태 전에 다시 시작한다(UE 3738–3748).
    if (!frame.haveEntered) {
        StateTreeTransitionResult globalTransition = transition;
        globalTransition.currentState = StateTreeStateHandle::Invalid();
        globalTransition.changeType = StateTreeStateChangeType::Sustained;
        result = StateTreePriorityRunStatus(result, StartGlobals(globalTransition));
        if (result == StateTreeRunStatus::Failed) {
            state_.hasPendingCompletedState = true;
            return result;
        }
    }

    bool targetReached = false;
    for (uint32 index = 0; index < selection.states.Num(); ++index) {
        const StateTreeActiveState selected = selection.states[index];
        const bool common = frame.activeStates.Contains(selected.id);
        targetReached = targetReached || selected.id == selection.target.id;
        const bool sustained = common && targetReached;
        // 대상 위의 공통 조상은 다시 들어가지 않는다("replan from this state").
        if (common && !sustained) {
            continue;
        }

        const StateTreeCompactState& state = StateOf(selected.state);
        if (!sustained) {
            if (!frame.activeStates.Push(selected)) {
                platform::Fatal("StateTree active path is full");
            }

            if (auto made = PushStateSlots(selected); !made) {
                // SRD26: 만들다 만 자리는 소멸됐다. 그 상태는 활성에 넣지 않는다.
                Log::Error(
                    LogStateTree,
                    "State Tree ({Asset}) state ({State}) instance data can't be made: {Code}",
                    templ_.AssetName(), StateNameOf(selected.state), ErrorCodeName(made.Error()));
                PopActiveState();
                RequestStop(StateTreeRunStatus::Failed);
                result = StateTreeRunStatus::Failed;
                break;
            }

            // SRD31: 다시 들어간 같은 상태가 앞 완료 bit를 보지 않게 한다.
            StateTreeTasksCompletionStatus reset = StateTasksStatus(selected.state);
            reset.ResetStatus();
        }

        const uint32 activeIndex = frame.activeStates.IndexOfReverse(selected.id);
        // 9.7절: 유지되는 상태는 새로 고른 event가 있을 때만 바꾼다.
        if (!sustained || selection.events[index].Get() != nullptr) {
            frame.stateEvents[activeIndex] = selection.events[index];
        }

        const uint32 depth = activeIndex + 1;
        transition.currentState = selected.state;
        transition.changeType =
            sustained ? StateTreeStateChangeType::Sustained : StateTreeStateChangeType::Changed;
        Log::Debug(LogStateTree, "{Indent}State '{State}' ({ChangeType})", Indent(depth),
                   StateNameOf(selected.state), ChangeTypeName(transition.changeType));

        if (state.hasStateChangeConditions &&
            !CallStateChangeConditions(selected.state, ConditionEvent::EnterState, transition,
                                       StateTreeRunStatus::Unset) &&
            !sustained) {
            // SRD34: condition이 하나도 불리지 않았다. 새 상태는 자리 실패처럼 활성에서 빼서 Enter
            // 없는 Exit가 없게 한다. Sustained면 그 event만 빠지고 task 들어가기는 이어 간다(task
            // 짝).
            PopStateSlots(selected.state);
            PopActiveState();
            result = StateTreeRunStatus::Failed;
            break;
        }

        StateTreeTasksCompletionStatus status = StateTasksStatus(selected.state);
        for (uint32 offset = 0; offset < state.tasksNum; ++offset) {
            const uint32 nodeIndex = static_cast<uint32>(state.tasksBegin) + offset;
            const StateTreeRuntimeTask& task = TaskAt(nodeIndex);
            if (!task.TaskEnabled()) {
                Log::Trace(LogStateTree, "{Indent}Skipped 'EnterState' for disabled Task: '{Node}'",
                           Indent(1), task.NodeName());
                continue;
            }

            frame.activeNodeIndex = StateTreeIndex16{static_cast<uint16>(nodeIndex)};
            // 7.8절: 호출 여부와 상관없이 입력을 복사한다(UE 3833–3837).
            static_cast<void>(CopyInputs(task));
            if (!sustained || task.ShouldStateChangeOnReselect()) {
                Log::Debug(LogStateTree, "{Indent}Task '{Node}'.EnterState()", Indent(depth),
                           task.NodeName());
                const StateTreeRunStatus entered = CallNode(selected.state, task, [&]() noexcept {
                    return task.EnterState(context_, transition);
                });
                const StateTreeTaskStatus previous = status.Status(offset);
                const StateTreeTaskStatus kept =
                    status.SetStatusWithPriority(offset, StateTreeToTaskStatus(entered));
                if (kept != StateTreeTaskStatus::Failed) {
                    CopyOutputs(task);
                }

                BroadcastCompletion(task, previous, kept);

                // 부르지 않은 task는 결과에 넣지 않는다(UE 3842–3880 — 병합이 호출 블록 안).
                if (status.IsConsideredForCompletion(offset)) {
                    result = StateTreePriorityRunStatus(result, StateTreeToRunStatus(kept));
                    if (result == StateTreeRunStatus::Failed) {
                        break;
                    }
                }
            }
        }

        if (result == StateTreeRunStatus::Failed) {
            break;
        }
    }

    // 옮겨 가지 않은 임시 자리는 쓸 데가 없다(8.6절).
    selectedParameters_.Empty();
    // Start의 선택은 event를 소비하지 않는다(9.7절). 전환의 선택은 이미 소비했다.
    droppedEvents_.Empty();
    state_.hasPendingCompletedState = result != StateTreeRunStatus::Running;
    return result;
}

void StateTreeExecutionCore::ExitState(const StateTreeSelectionResult* selection,
                                       StateTreeTransitionResult transition) noexcept {
    if (!state_.hasFrame) {
        return;
    }

    // 7.8절: 나가기 처음에 활성 노드 전체를 복사한다(UE 3929).
    CopyAllBindingsOnExit();
    StateTreeExecutionFrame& frame = state_.frame;
    if (Log::IsEnabled(LogLevel::Debug, LogStateTree)) {
        char storage[StateTreeEnterExitPathTextBytes];
        FixedStringBuilder path{Span<char>(storage)};
        AppendPath(path, frame.activeStates.View());
        Log::Debug(LogStateTree, "Exit state '{Path}' ({Count})", path.View(),
                   state_.stateChangeCount);
    }

    // 활성과 선택의 앞쪽 공통 id 경로, 그 안에 선택 대상이 있는지다(UE 3920–3940).
    uint32 commonCount = 0;
    bool targetRetained = false;
    if (selection != nullptr) {
        while (commonCount < frame.activeStates.Num() && commonCount < selection->states.Num() &&
               frame.activeStates[commonCount].id == selection->states[commonCount].id) {
            targetRetained =
                targetRetained || frame.activeStates[commonCount].id == selection->target.id;
            ++commonCount;
        }
    }

    bool reachedEnd = true;
    for (uint32 index = frame.activeStates.Num(); index != 0; --index) {
        const StateTreeActiveState exiting = frame.activeStates[index - 1];
        const bool common = index - 1 < commonCount;
        if (common && !targetRetained) {
            reachedEnd = false;
            break;
        }

        const StateTreeCompactState& state = StateOf(exiting.state);
        transition.currentState = exiting.state;
        transition.changeType =
            common ? StateTreeStateChangeType::Sustained : StateTreeStateChangeType::Changed;
        Log::Debug(LogStateTree, "{Indent}State '{State}' ({ChangeType})", Indent(index),
                   StateNameOf(exiting.state), ChangeTypeName(transition.changeType));

        // 들어가기를 부른 task만 역순으로 나간다.
        const uint32 tasksEnd = static_cast<uint32>(state.tasksBegin) + state.tasksNum;
        const uint32 enteredEnd = StateTreeEnteredEnd(frame.activeNodeIndex);
        const uint32 end = enteredEnd < tasksEnd ? enteredEnd : tasksEnd;
        for (uint32 nodeIndex = end; nodeIndex > state.tasksBegin; --nodeIndex) {
            const StateTreeRuntimeTask& task = TaskAt(nodeIndex - 1);
            if (!task.TaskEnabled()) {
                Log::Trace(LogStateTree, "{Indent}Skipped 'ExitState' for disabled Task: '{Node}'",
                           Indent(1), task.NodeName());
            } else if (!common || task.ShouldStateChangeOnReselect()) {
                Log::Debug(LogStateTree, "{Indent}Task '{Node}'.ExitState()", Indent(index),
                           task.NodeName());
                CallNode(exiting.state, task,
                         [&]() noexcept { task.ExitState(context_, transition); });
                CopyOutputs(task);
            }

            frame.activeNodeIndex = StateTreeNodeBefore(nodeIndex - 1);
        }

        if (state.hasStateChangeConditions) {
            CallStateChangeConditions(exiting.state, ConditionEvent::ExitState, transition,
                                      StateTreeRunStatus::Unset);
        }

        if (!common) {
            PopStateSlots(exiting.state);
            PopActiveState();
        }

        if (common && exiting.id == selection->target.id) {
            reachedEnd = false;
            break;
        }
    }

    if (!reachedEnd) {
        return;
    }

    // 활성 상태를 모두 뺐다: frame 마무리(UE ExitPreviousFrame — 4.9절 2).
    StateTreeTransitionResult globalTransition = transition;
    globalTransition.currentState = StateTreeStateHandle::Invalid();
    if (selection == nullptr) {
        globalTransition.changeType = StateTreeStateChangeType::Changed;
        StopGlobals(globalTransition);
        data_.DestroyFrame();
    } else if (!selection->newRoot) {
        // 뿌리 상태 자신이 새 상태로 다시 골라졌다: 전역을 Sustained로 멈추고 들어가기가 다시
        // 시작한다. 전역 자리는 둔다.
        globalTransition.changeType = StateTreeStateChangeType::Sustained;
        StopGlobals(globalTransition);
    }
}

void StateTreeExecutionCore::StateCompleted() noexcept {
    if (!state_.hasFrame) {
        return;
    }

    StateTreeExecutionFrame& frame = state_.frame;
    if (Log::IsEnabled(LogLevel::Debug, LogStateTree)) {
        char storage[StateTreeEnterExitPathTextBytes];
        FixedStringBuilder path{Span<char>(storage)};
        AppendPath(path, frame.activeStates.View());
        Log::Debug(LogStateTree, "State completed '{Path}' ({Count})", path.View(),
                   state_.stateChangeCount);
    }

    const StateTreeRunStatus completion = state_.lastTickStatus;
    const StateTreeTransitionResult noTransition;
    for (uint32 index = frame.activeStates.Num(); index != 0; --index) {
        const StateTreeStateHandle handle = frame.activeStates[index - 1].state;
        const StateTreeCompactState& state = StateOf(handle);
        for (uint32 nodeIndex = static_cast<uint32>(state.tasksBegin) + state.tasksNum;
             nodeIndex > state.tasksBegin; --nodeIndex) {
            if (!HasEntered(nodeIndex - 1)) {
                continue;
            }

            const StateTreeRuntimeTask& task = TaskAt(nodeIndex - 1);
            if (!task.TaskEnabled()) {
                continue;
            }

            CallNode(handle, task, [&]() noexcept {
                task.StateCompleted(context_, completion, frame.activeStates);
            });
        }

        if (state.hasStateChangeConditions) {
            CallStateChangeConditions(handle, ConditionEvent::StateCompleted, noTransition,
                                      completion);
        }
    }
}

StateTreeRunStatus
StateTreeExecutionCore::StartGlobals(StateTreeTransitionResult transition) noexcept {
    StateTreeExecutionFrame& frame = state_.frame;
    frame.haveEntered = true;
    StateTreeRunStatus result = StateTreeRunStatus::Running;

    const uint32 evaluatorsEnd =
        static_cast<uint32>(templ_.EvaluatorsBegin()) + templ_.EvaluatorsNum();
    for (uint32 nodeIndex = templ_.EvaluatorsBegin(); nodeIndex < evaluatorsEnd; ++nodeIndex) {
        const StateTreeRuntimeEvaluator& evaluator = EvaluatorAt(nodeIndex);
        frame.activeNodeIndex = StateTreeIndex16{static_cast<uint16>(nodeIndex)};
        static_cast<void>(CopyInputs(evaluator));
        Log::Debug(LogStateTree, "  Start: '{Node}'", evaluator.NodeName());
        CallNode(StateTreeStateHandle::Invalid(), evaluator,
                 [&]() noexcept { evaluator.TreeStart(context_); });
        CopyOutputs(evaluator);
    }

    StateTreeTasksCompletionStatus status = GlobalTasksStatus();
    for (uint32 offset = 0; offset < templ_.GlobalTasksNum(); ++offset) {
        const uint32 nodeIndex = static_cast<uint32>(templ_.GlobalTasksBegin()) + offset;
        const StateTreeRuntimeTask& task = TaskAt(nodeIndex);
        if (!task.TaskEnabled()) {
            Log::Trace(LogStateTree, "{Indent}Skipped 'EnterState' for disabled Task: '{Node}'",
                       Indent(1), task.NodeName());
            continue;
        }

        frame.activeNodeIndex = StateTreeIndex16{static_cast<uint16>(nodeIndex)};
        static_cast<void>(CopyInputs(task));
        Log::Debug(LogStateTree, "  Start: '{Node}'", task.NodeName());
        const StateTreeRunStatus entered =
            CallNode(StateTreeStateHandle::Invalid(), task,
                     [&]() noexcept { return task.EnterState(context_, transition); });
        const StateTreeTaskStatus previous = status.Status(offset);
        const StateTreeTaskStatus kept =
            status.SetStatusWithPriority(offset, StateTreeToTaskStatus(entered));
        if (kept != StateTreeTaskStatus::Failed) {
            CopyOutputs(task);
        }

        BroadcastCompletion(task, previous, kept);

        if (status.IsConsideredForCompletion(offset)) {
            result = StateTreePriorityRunStatus(result, StateTreeToRunStatus(kept));
            if (result == StateTreeRunStatus::Failed) {
                break;
            }
        }
    }

    return result;
}

void StateTreeExecutionCore::StopGlobals(StateTreeTransitionResult transition) noexcept {
    StateTreeExecutionFrame& frame = state_.frame;
    if (!frame.haveEntered) {
        return;
    }

    // 시작한 것만 역순으로 멈춘다(activeNodeIndex — 4.10절 2).
    const uint32 globalsBegin = templ_.GlobalTasksBegin();
    const uint32 globalsEnd = globalsBegin + templ_.GlobalTasksNum();
    uint32 enteredEnd = StateTreeEnteredEnd(frame.activeNodeIndex);
    for (uint32 nodeIndex = enteredEnd < globalsEnd ? enteredEnd : globalsEnd;
         nodeIndex > globalsBegin; --nodeIndex) {
        const StateTreeRuntimeTask& task = TaskAt(nodeIndex - 1);
        if (!task.TaskEnabled()) {
            Log::Trace(LogStateTree, "{Indent}Skipped 'ExitState' for disabled Task: '{Node}'",
                       Indent(1), task.NodeName());
        } else {
            Log::Debug(LogStateTree, "  Stop: '{Node}'", task.NodeName());
            CallNode(StateTreeStateHandle::Invalid(), task,
                     [&]() noexcept { task.ExitState(context_, transition); });
            CopyOutputs(task);
        }

        frame.activeNodeIndex = StateTreeNodeBefore(nodeIndex - 1);
    }

    const uint32 evaluatorsBegin = templ_.EvaluatorsBegin();
    const uint32 evaluatorsEnd = evaluatorsBegin + templ_.EvaluatorsNum();
    enteredEnd = StateTreeEnteredEnd(frame.activeNodeIndex);
    for (uint32 nodeIndex = enteredEnd < evaluatorsEnd ? enteredEnd : evaluatorsEnd;
         nodeIndex > evaluatorsBegin; --nodeIndex) {
        const StateTreeRuntimeEvaluator& evaluator = EvaluatorAt(nodeIndex - 1);
        Log::Debug(LogStateTree, "  Stop: '{Node}'", evaluator.NodeName());
        CallNode(StateTreeStateHandle::Invalid(), evaluator,
                 [&]() noexcept { evaluator.TreeStop(context_); });
        CopyOutputs(evaluator);
        frame.activeNodeIndex = StateTreeNodeBefore(nodeIndex - 1);
    }

    frame.activeNodeIndex = StateTreeIndex16{};
    frame.haveEntered = false;
}

void StateTreeExecutionCore::PopActiveState() noexcept {
    StateTreeExecutionFrame& frame = state_.frame;
    RemoveDelayedTransitionsOf(frame.activeStates.Last().id);
    data_.listeners_.RemoveState(frame.activeStates.Last().id);
    frame.activeStates.Pop();
    frame.stateEvents[frame.activeStates.Num()] = nullptr;
}

Result<void> StateTreeExecutionCore::PushStateSlots(const StateTreeActiveState& entering) noexcept {
    const StateTreeCompactState& state = StateOf(entering.state);
    Array<StateTreeInstanceValue>& slots = data_.slots_;
    const usize first = slots.Size();
    // 활성 경로 자리는 0부터 연속이다(3.8절 — 상태 첫 자리 = 매개변수 자리).
    if (first != state.parameterDataHandle.index) {
        platform::Fatal("StateTree active slots are out of order");
    }

    const Span<const StateTreeInstanceValue> templates = templ_.InstanceTemplates();
    auto rollback = [&](Result<void> failure) noexcept {
        static_cast<void>(slots.TryRemoveAt(first, slots.Size() - first));
        return failure;
    };

    if (auto reserved = slots.TryReserve(first + state.instanceDataNum); !reserved) {
        return reserved;
    }

    // 자리 수만큼 빈 값을 두고 매개변수·task 자리를 채운다(instance 없는 task 자리는 빈 값).
    if (auto resized = slots.TryResize(first + state.instanceDataNum); !resized) {
        return rollback(Move(resized));
    }

    StateTreeInstanceValue* selectedValue = nullptr;
    for (StateTreeSelectedParameters& selected : selectedParameters_) {
        if (selected.stateId == entering.id) {
            selectedValue = &selected.value;
            break;
        }
    }

    if (selectedValue != nullptr) {
        slots[first] = Move(*selectedValue);
    } else if (state.parameterTemplateIndex.IsValid()) {
        auto parameters = templates[state.parameterTemplateIndex.value].TryClone(data_.allocator_);
        if (!parameters) {
            return rollback(Result<void>::Failure(parameters.Error()));
        }

        slots[first] = Move(parameters.Value());
    }

    for (uint32 offset = 0; offset < state.tasksNum; ++offset) {
        const StateTreeRuntimeTask& task = TaskAt(static_cast<uint32>(state.tasksBegin) + offset);
        const StateTreeDataHandle slot = task.InstanceDataHandle();
        if (!slot.IsValid() || !task.InstanceTemplateIndex().IsValid()) {
            continue;
        }

        if (slot.index < first || slot.index >= slots.Size()) {
            platform::Fatal("StateTree task slot is outside of its state");
        }

        auto value = templates[task.InstanceTemplateIndex().value].TryClone(data_.allocator_);
        if (!value) {
            return rollback(Result<void>::Failure(value.Error()));
        }

        slots[slot.index] = Move(value.Value());
    }

    return Result<void>::Success();
}

void StateTreeExecutionCore::PopStateSlots(StateTreeStateHandle handle) noexcept {
    const StateTreeCompactState& state = StateOf(handle);
    Array<StateTreeInstanceValue>& slots = data_.slots_;
    if (slots.Size() !=
        static_cast<usize>(state.parameterDataHandle.index) + state.instanceDataNum) {
        platform::Fatal("StateTree active slots are out of order");
    }

    static_cast<void>(slots.TryRemoveAt(state.parameterDataHandle.index, state.instanceDataNum));
}

} // namespace rocks
