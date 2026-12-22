#pragma once

#include <Base/Types.h>
#include <StateTree/Execution/StateTreeActiveStates.h>
#include <StateTree/Execution/StateTreeExecutionTypes.h>
#include <StateTree/Execution/StateTreeSharedEvent.h>
#include <StateTree/StateTreeTypes.h>

namespace rocks {

// 실행 frame 하나다(UE FStateTreeExecutionFrame 중 SR1b 칸 — Docs/Design/StateTree 4.3절). SR1b는
// frame을 하나만 둔다(SRD22). 전역 자리·활성 자리는 StateTreeInstanceData가 가진다.
struct StateTreeExecutionFrame {
    // frame 뿌리 상태다(다른 맨 위 뿌리로 가는 전환이 바꾼다).
    StateTreeStateHandle rootState;
    StateTreeActiveStates activeStates;
    // 활성 상태가 들어갈 때 받은 event다(activeStates와 같은 번호, 없으면 빈 포인터 — SRD61).
    StateTreeSharedEvent stateEvents[StateTreeMaxActiveStates];
    // 완료 칸 두 버퍼다(4.4절 — 버퍼 0은 전역 task).
    uint32 firstCompletionBits[StateTreeMaxTasksStatusMasks]{};
    uint32 secondCompletionBits[StateTreeMaxTasksStatusMasks]{};
    // 들어가기를 부른 마지막 노드 번호다(evaluator → 전역 task → 상태 task 순 — 4.10절 2).
    StateTreeIndex16 activeNodeIndex;
    // 전역 노드가 시작됐다(UE bHaveEntered).
    bool haveEntered = false;
    // frame이 활성 목록에 올랐다(들어가기가 첫 상태를 넣을 때 — UE는 Start의 init frame을 임시
    // frame으로 두고 상태 들어가기에서 활성 frame에 넣는다. 그 전 요청은 frame 없음이다 — 5.4절 3).
    bool listed = false;
};

} // namespace rocks
