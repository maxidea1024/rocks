#pragma once

#include <Base/Types.h>
#include <StateTree/Execution/StateTreeExecutionTypes.h>
#include <StateTree/StateTreeTypes.h>

namespace rocks {

// 실행 frame 하나의 실행 칸이다(UE FStateTreeExecutionFrame — Docs/Design/StateTree 4.3·10.9절).
// frame의 상태는 StateTreeExecutionState::activeStates가, 자리 값은 StateTreeInstanceData가 가진다.
struct StateTreeExecutionFrame {
    // 이 frame의 첫 활성 자리 번호다. 컴파일이 준 자리 번호는 여기서 센다.
    uint32 slotsBegin = 0;
    // 완료 칸 두 버퍼다(4.4절 — 버퍼 0은 전역 task).
    uint32 firstCompletionBits[StateTreeMaxTasksStatusMasks]{};
    uint32 secondCompletionBits[StateTreeMaxTasksStatusMasks]{};
    // 들어가기를 부른 마지막 노드 번호다(evaluator → 전역 task → 상태 task 순 — 4.10절 2).
    StateTreeIndex16 activeNodeIndex;
    // 전역 노드가 시작됐다(UE bHaveEntered — 첫 frame만).
    bool haveEntered = false;
};

} // namespace rocks
