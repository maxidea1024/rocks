#pragma once

#include "StateTreeSelectionResult.h"

#include <Base/Types.h>
#include <StateTree/Execution/StateTreeTransitionResult.h>

namespace rocks {

// 전환 판정이 고른 요청이다(UE FRequestTransitionResult — Docs/Design/StateTree 4.11절). valid가
// 거짓이면 요청이 없다. 대상이 무효(None)인 요청은 낮은 전환을 가린 뒤 판정 끝에 지워진다.
struct StateTreeRequestedTransition {
    bool valid = false;
    // 요청한 상태나 전역 task가 든 실행 tree의 id다.
    uint32 tree = 0;
    // 콜백에 넘길 전환이다(소스 id·대상·우선순위·그때 lastTickStatus).
    StateTreeTransitionResult transition;
    // 요청한 에셋 전환이다(실행 사건만 쓴다 — 14.2절). 노드의 요청과 뿌리로 돌아가기는 무효다.
    StateTreeIndex16 index;
    // 대상이 상태일 때의 선택이다.
    StateTreeSelectionResult selection;
};

} // namespace rocks
