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
    // 상태 task의 완료 칸 두 버퍼다(4.4절 — 전역 task의 것은 실행 tree에 있다).
    uint32 firstCompletionBits[StateTreeMaxTasksStatusMasks]{};
    uint32 secondCompletionBits[StateTreeMaxTasksStatusMasks]{};
    // 들어가기를 부른 마지막 상태 task 번호다(4.10절 2).
    StateTreeIndex16 activeNodeIndex;
};

} // namespace rocks
