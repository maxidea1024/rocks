#pragma once

#include <StateTree/StateTreeTypes.h>

namespace rocks {

// 전환 요청이다(UE FStateTreeTransitionRequest의 쓰는 쪽 칸 — Docs/Design/StateTree 5.4절).
// StateTreeExecutionContext::RequestTransition에 넘긴다. 저장하지 않는 실행 인자다.
//
// 사용 예(task TriggerTransitions 안):
//   context.RequestTransition(StateTreeTransitionRequest{attackState,
//                                                        StateTreeTransitionPriority::High});
struct StateTreeTransitionRequest {
    // 갈 상태다. 완료 handle(Succeeded·Failed·Stopped)이면 tree가 그 결과로 끝난다. 무효(None)면
    // 아무 데도 가지 않고 더 낮은 우선순위 전환만 가린다.
    StateTreeStateHandle targetState;
    StateTreeTransitionPriority priority = StateTreeTransitionPriority::Normal;
    // 대상을 고르지 못했을 때의 대안이다.
    StateTreeSelectionFallback fallback = StateTreeSelectionFallback::None;
};

} // namespace rocks
