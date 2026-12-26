#include "StateTreeExecutionCore.h"
#include "../StateTreeLog.h"

#include <Platform/Fatal.h>
#include <StateTree/Execution/StateTreeExecutionTypes.h>
#include <StateTree/Runtime/StateTreeRuntimeTask.h>

// task tick이다(UE TickTasks·TickTasksInternal — Docs/Design/StateTree 4.10절 3). 전역 노드도
// 여기서 tick한다(TickGlobalNodesFollowingTreeHierarchy 참 — 4.1절).
namespace rocks {

StateTreeRunStatus StateTreeExecutionCore::TickTasks(float deltaTime) noexcept {
    state_.hasPendingCompletedState = false;
    if (!state_.hasFrame) {
        return StateTreeRunStatus::Failed;
    }

    const StateTreeDebugPhaseScope phase(*this, StateTreeDebugPhase::TickingTasks);
    const StateTreeActiveStates& active = state_.activeStates;
    // 들어가기 실패는 requestedStop으로 다음 task tick 전에 멈춘다 — 빈 활성 경로는 내부 오류다
    // (UE는 ensure 뒤 Succeeded — 4.10절 3).
    if (active.IsEmpty()) {
        platform::Fatal("StateTree has no active states while running");
    }

    uint32 enabledTasks = 0;
    const StateTreeTaskStatus globalTicked = TickGlobals(deltaTime);
    if (globalTicked != StateTreeTaskStatus::Running) {
        RequestStop(StateTreeToRunStatus(globalTicked));
    } else {
        bool shouldTick = true;
        // 실패로 더 보지 않는 frame이다(처음은 없음).
        uint32 stoppedFrame = static_cast<uint32>(active.Frames().Size());
        for (uint32 index = 0; index < active.Num(); ++index) {
            const StateTreeStateHandle handle = active[index].state;
            const TreeScope tree(*this, active.TreeOf(index));
            // 부른 tree의 전역이 끝나면 그 상태들과 더 깊은 frame은 돌지 않는다(10.10절).
            if (index != 0 && active.BeginsTree(index) &&
                TickGlobals(deltaTime) != StateTreeTaskStatus::Running) {
                break;
            }

            // 상태가 실패하면 그 frame은 거기서 멈춘다. 더 깊은 frame의 task는 돌지 않지만 매개변수
            // 복사와 부른 tree의 전역은 한다(UE와 같다).
            if (active.FrameOf(index) == stoppedFrame) {
                continue;
            }

            const StateTreeCompactState& state = StateOf(handle);
            if (state.tasksNum != 0) {
                Log::Trace(LogStateTree, "{Indent}State '{State}'", Indent(index + 1),
                           StateNameOf(handle));
            }

            // 8.6절: 이 상태의 task보다 먼저다. tick할 task가 없어도 복사한다(UE 4820).
            CopyParametersOnTick(handle);
            enabledTasks += state.enabledTasksNum;
            if (state.hasTickTasks ||
                (data_.Root().events_.HasEvents() && state.hasTickTasksOnlyOnEvents)) {
                const StateTreeDebugPhaseScope stateTicking(
                    *this, StateTreeDebugPhase::TickingTasks, handle);
                StateTreeTasksCompletionStatus status = StateTasksStatus(index);
                const bool ticked =
                    TickTaskRange(FrameOf(index).activeNodeIndex, handle, state.tasksBegin,
                                  state.tasksNum, status, shouldTick, deltaTime, index + 1);
                shouldTick = ticked && !status.HasAnyFailed();
                if (!ticked) {
                    stoppedFrame = active.FrameOf(index);
                }
            }
        }
    }

    // 결과 모으기(UE 4880–4921). 부른 tree의 전역이 끝난 것은 이 Tick의 결과가 아니다. 전환 판정이
    // 연결 상태의 결과로 옮긴다(CompleteCallers).
    const bool calledCompleted = HasCompletedCalledTree();
    const StateTreeTaskStatus globalResult = GlobalTasksStatus().CompletionStatus();
    StateTreeRunStatus stateResult = StateTreeRunStatus::Running;
    for (uint32 index = 0; index < active.Num(); ++index) {
        const StateTreeTaskStatus status = StateTasksStatus(index).CompletionStatus();
        stateResult = StateTreePriorityRunStatus(stateResult, StateTreeToRunStatus(status));
        if (stateResult == StateTreeRunStatus::Failed) {
            break;
        }
    }

    if (globalResult != StateTreeTaskStatus::Running) {
        const StateTreeRunStatus globalRun = StateTreeToRunStatus(globalResult);
        Log::Debug(LogStateTree, "Global tasks completed ({Status}), stopping the tree",
                   StateTreeRunStatusName(globalRun));
        RequestStop(globalRun);
    } else if (enabledTasks == 0 && stateResult == StateTreeRunStatus::Running &&
               !calledCompleted) {
        // 켜진 task가 없으면 마지막 활성 상태가 끝난다(UE "No enabled tasks, done ticking").
        StateTreeTasksCompletionStatus last = StateTasksStatus(active.Num() - 1);
        last.SetCompletionStatus(StateTreeTaskStatus::Succeeded);
        stateResult = StateTreeRunStatus::Succeeded;
    }

    state_.hasPendingCompletedState = stateResult != StateTreeRunStatus::Running ||
                                      globalResult != StateTreeTaskStatus::Running ||
                                      calledCompleted;
    return stateResult;
}

StateTreeTaskStatus StateTreeExecutionCore::TickGlobals(float deltaTime) noexcept {
    TickEvaluators(deltaTime);
    StateTreeTasksCompletionStatus status = GlobalTasksStatus();
    // 9.8절: event가 있을 때만 도는 task는 부르는 순간의 대기열을 본다.
    const bool wantsTick =
        templ_->HasGlobalTickTasks() ||
        (data_.Root().events_.HasEvents() && templ_->HasGlobalTickTasksOnlyOnEvents());
    if (!status.HasAnyFailed() && wantsTick) {
        const StateTreeDebugPhaseScope phase(*this, StateTreeDebugPhase::TickingGlobalTasks);
        TickTaskRange(tree_->activeNodeIndex, StateTreeStateHandle::Invalid(),
                      templ_->GlobalTasksBegin(), templ_->GlobalTasksNum(), status, true, deltaTime,
                      0);
    }

    return status.CompletionStatus();
}

bool StateTreeExecutionCore::TickTaskRange(StateTreeIndex16 entered, StateTreeStateHandle owner,
                                           uint32 begin, uint32 count,
                                           StateTreeTasksCompletionStatus& status, bool shouldTick,
                                           float deltaTime, uint32 depth) noexcept {
    for (uint32 offset = 0; offset < count; ++offset) {
        const uint32 nodeIndex = begin + offset;
        const StateTreeRuntimeTask& task = TaskAt(nodeIndex);
        if (!task.TaskEnabled()) {
            Log::Trace(LogStateTree, "{Indent}  Skipped 'Tick' for disabled Task: '{Node}'",
                       Indent(depth), task.NodeName());
            continue;
        }

        if (!HasEntered(entered, nodeIndex)) {
            Log::Trace(LogStateTree,
                       "{Indent}  Skipped 'Tick' for task that didn't get the EnterState: '{Node}'",
                       Indent(depth), task.NodeName());
            return false;
        }

        const bool running = status.IsRunning(offset);
        const bool wantsTick = task.ShouldCallTick() || (task.ShouldCallTickOnlyOnEvents() &&
                                                         data_.Root().events_.HasEvents());
        const bool callTick = running && shouldTick && wantsTick;
        if (callTick) {
            // 7.8절: tick하는 task만 복사한다(UE CopyBoundPropertiesOnNonTickedTask 거짓).
            if (task.ShouldCopyBoundPropertiesOnTick()) {
                static_cast<void>(CopyInputs(task));
            }

            Log::Trace(LogStateTree, "{Indent}  Tick: '{Node}'", Indent(depth), task.NodeName());
            const StateTreeRunStatus ticked =
                CallNode(owner, task, [&]() noexcept { return task.Tick(context_, deltaTime); });
            const StateTreeTaskStatus previous = status.Status(offset);
            const StateTreeTaskStatus kept =
                status.SetStatusWithPriority(offset, StateTreeToTaskStatus(ticked));
            if (kept != StateTreeTaskStatus::Failed) {
                CopyOutputs(task);
            }

            ReportNode(StateTreeDebugEventKind::Task,
                       kept == StateTreeTaskStatus::Running ? StateTreeDebugEventType::Ticked
                                                            : StateTreeDebugEventType::Completed,
                       owner, nodeIndex, StateTreeToRunStatus(kept));
            BroadcastCompletion(task, previous, kept);

            if (status.IsConsideredForCompletion(offset) && kept == StateTreeTaskStatus::Failed) {
                return false;
            }
        } else {
            Log::Trace(LogStateTree, "{Indent}  Tick: '{Node}' [not ticked]", Indent(depth),
                       task.NodeName());
            if (!running && shouldTick && status.HasAnyFailed()) {
                shouldTick = false;
            }
        }
    }

    return shouldTick;
}

} // namespace rocks
