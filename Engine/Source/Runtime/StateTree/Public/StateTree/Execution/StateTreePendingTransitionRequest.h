#pragma once

#include <Base/Types.h>
#include <StateTree/Execution/StateTreeTransitionRequest.h>

namespace rocks {

// 요청 대기열의 원소다(UE FStateTreeTransitionRequest의 SourceStateID 칸 — Docs/Design/StateTree
// 5.4절 3). 판정 밖에서 부른 RequestTransition이 넣고 다음 판정 처음에 소비한다.
struct StateTreePendingTransitionRequest {
    // 요청을 낸 활성 상태 id다. 소비 때 활성에 없으면 요청은 무시된다.
    uint32 sourceStateId = 0;
    StateTreeTransitionRequest request;
};

} // namespace rocks
