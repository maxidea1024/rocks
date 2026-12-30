#pragma once

#include <Base/Types.h>
#include <StateTree/StateTreeCompactEventDesc.h>
#include <StateTree/StateTreeRandomDuration.h>
#include <StateTree/StateTreeTypes.h>

namespace rocks {

// template 전환 하나다(UE FCompactStateTransition 중 SR1 칸 — Docs/Design/StateTree 3.8절).
struct StateTreeCompactTransition {
    uint16 conditionsBegin = 0;
    uint8 conditionsNum = 0;
    // 대상이다(상태 번호·Succeeded·Failed, None 대상은 무효).
    StateTreeStateHandle state;
    // 기다리는 event다(OnEvent trigger만 — 9.3절).
    StateTreeCompactEventDesc requiredEvent;
    // 듣는 dispatcher 번호다(OnDelegate trigger만 — 9.12절).
    StateTreeIndex16 requiredDelegate;
    // 지연이다(UE Delay — 비면 바로 전환한다. 완료 계열 trigger는 늘 비어 있다, 9.11절).
    StateTreeRandomDuration delay;
    StateTreeTransitionTrigger trigger = StateTreeTransitionTrigger::None;
    StateTreeTransitionPriority priority = StateTreeTransitionPriority::Normal;
    StateTreeSelectionFallback fallback = StateTreeSelectionFallback::None;
    StateTreeTransitionChangeTypeRules changeTypeTargetStateRule =
        StateTreeTransitionChangeTypeRules::Default;
    bool transitionEnabled = true;
    // 전환 요청이 성공하면 그 event를 대기열에서 뺀다(OnEvent trigger만).
    bool consumeEventOnSelect = false;
    // 전환 condition 평가 범위 instance 요구(byte 크기·정렬 — 4.13절)다.
    uint32 conditionScopeSize = 0;
    uint32 conditionScopeAlignment = 1;
};

} // namespace rocks
