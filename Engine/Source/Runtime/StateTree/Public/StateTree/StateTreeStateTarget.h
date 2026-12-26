#pragma once

#include <StateTree/StateTreeTypes.h>

namespace rocks {

// 컴파일이 StateTreeStateLink를 푼 것이다(UE FStateTreeStateLink의 StateHandle·Fallback —
// Docs/Design/StateTree 13.8절). StateTreeBuildContext::ResolveStateLink가 준다. 번호는 그
// template의 것이다.
//
// 사용 예:
//   context.RequestTransition(target.state, StateTreeTransitionPriority::High, target.fallback);
struct StateTreeStateTarget {
    // 대상 상태다. link가 None이면 무효다(전환하지 않는다).
    StateTreeStateHandle state = StateTreeStateHandle::Invalid();
    // 대상을 선택하지 못할 때의 규칙이다.
    StateTreeSelectionFallback fallback = StateTreeSelectionFallback::None;
};

} // namespace rocks
