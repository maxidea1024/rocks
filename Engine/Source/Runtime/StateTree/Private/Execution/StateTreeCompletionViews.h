#pragma once

#include <Platform/Fatal.h>
#include <StateTree/Execution/StateTreeExecutionFrame.h>
#include <StateTree/Execution/StateTreeExecutionTypes.h>
#include <StateTree/Execution/StateTreeTasksCompletionStatus.h>
#include <StateTree/StateTreeCompactState.h>
#include <StateTree/StateTreeTemplate.h>

namespace rocks {

// 전역 task 묶음의 완료 칸이다. frame이 view보다 오래 살아야 한다.
inline StateTreeTasksCompletionStatus
StateTreeGlobalTasksView(StateTreeExecutionFrame& frame, const StateTreeTemplate& templ) noexcept {
    return StateTreeTasksCompletionStatus(
        &frame.firstCompletionBits[0], &frame.secondCompletionBits[0],
        templ.CompletionGlobalTasksMask(), 0, templ.GlobalTasksNum(),
        templ.CompletionGlobalTasksControl());
}

// 상태 하나의 완료 칸이다. frame이 view보다 오래 살아야 한다.
inline StateTreeTasksCompletionStatus
StateTreeStateTasksView(StateTreeExecutionFrame& frame,
                        const StateTreeCompactState& state) noexcept {
    const uint32 buffer = state.completionTasksMaskBufferIndex;
    if (buffer >= StateTreeMaxTasksStatusMasks) {
        platform::Fatal("StateTree state completion buffer is out of range");
    }

    return StateTreeTasksCompletionStatus(
        &frame.firstCompletionBits[buffer], &frame.secondCompletionBits[buffer],
        state.completionTasksMask, state.completionTasksMaskBitsOffset, state.tasksNum,
        state.completionTasksControl);
}

} // namespace rocks
