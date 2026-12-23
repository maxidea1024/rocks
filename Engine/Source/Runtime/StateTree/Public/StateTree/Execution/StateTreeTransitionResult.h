#pragma once

#include <Base/Types.h>
#include <StateTree/StateTreeTypes.h>

namespace rocks {

// 상태 변화를 일으킨 전환이다(UE FStateTreeTransitionResult 중 SR1b 칸 — Docs/Design/StateTree
// 4.2절). 들어가기·나가기 콜백에 넘긴다. 상태 id는 모든 frame에서 하나뿐이라 frame은 적지 않는다.
struct StateTreeTransitionResult {
    // 전환을 낸 상태의 id다(0은 없음 — 시작·Stop).
    uint32 sourceStateId = 0;
    // 요청 대상이다(완료 handle일 수 있다).
    StateTreeStateHandle targetState;
    // 콜백 중인 상태다(전역 노드는 무효).
    StateTreeStateHandle currentState;
    StateTreeRunStatus currentRunStatus = StateTreeRunStatus::Unset;
    StateTreeStateChangeType changeType = StateTreeStateChangeType::Changed;
    StateTreeTransitionPriority priority = StateTreeTransitionPriority::None;
};

} // namespace rocks
