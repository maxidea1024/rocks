#pragma once

#include <Base/Types.h>
#include <StateTree/Execution/StateTreeActiveStates.h>
#include <StateTree/Execution/StateTreeExecutionTypes.h>
#include <StateTree/StateTreeTypes.h>

namespace rocks {

// 실행 frame 하나다(UE FStateTreeExecutionFrame 중 SR1b 칸 — Docs/Design/StateTree 4.3절). SR1b는
// frame을 하나만 둔다(SRD22). 전역 자리·활성 자리는 StateTreeInstanceData가 가진다.
struct StateTreeExecutionFrame {
    // frame 뿌리 상태다(다른 맨 위 뿌리로 가는 전환이 바꾼다).
    StateTreeStateHandle rootState;
    StateTreeActiveStates activeStates;
    // 완료 칸 두 버퍼다(4.4절 — 버퍼 0은 전역 task).
    uint32 firstCompletionBits[StateTreeMaxTasksStatusMasks]{};
    uint32 secondCompletionBits[StateTreeMaxTasksStatusMasks]{};
    // 들어가기를 부른 마지막 노드 번호다(evaluator → 전역 task → 상태 task 순 — 4.10절 2).
    StateTreeIndex16 activeNodeIndex;
    // 전역 노드가 시작됐다(UE bHaveEntered).
    bool haveEntered = false;
};

} // namespace rocks
