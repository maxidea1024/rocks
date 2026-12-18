#pragma once

#include "StateTreeSelectionResult.h"

#include <StateTree/Execution/StateTreeTransitionResult.h>

namespace rocks {

// 전환 판정이 고른 요청이다(UE FRequestTransitionResult — Docs/Design/StateTree 4.11절). valid가
// 거짓이면 요청이 없다. 대상이 무효(None)인 요청은 낮은 전환을 가린 뒤 판정 끝에 지워진다.
struct StateTreeRequestedTransition {
    bool valid = false;
    // 콜백에 넘길 전환이다(소스 id·대상·우선순위·그때 lastTickStatus).
    StateTreeTransitionResult transition;
    // 대상이 상태일 때의 선택이다.
    StateTreeSelectionResult selection;
};

} // namespace rocks
