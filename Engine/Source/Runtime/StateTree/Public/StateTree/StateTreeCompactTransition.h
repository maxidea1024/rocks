#pragma once

#include <Base/Types.h>
#include <StateTree/StateTreeTypes.h>

namespace rocks {

// template 전환 하나다(UE FCompactStateTransition 중 SR1 칸 — Docs/Design/StateTree 3.8절).
struct StateTreeCompactTransition {
    uint16 conditionsBegin = 0;
    uint8 conditionsNum = 0;
    // 대상이다(상태 번호·Succeeded·Failed, None 대상은 무효).
    StateTreeStateHandle state;
    // 지연이다(UE Delay — 초. 완료 계열 trigger는 컴파일이 지운다).
    float delayDuration = 0.0f;
    float delayRandomVariance = 0.0f;
    StateTreeTransitionTrigger trigger = StateTreeTransitionTrigger::None;
    StateTreeTransitionPriority priority = StateTreeTransitionPriority::Normal;
    StateTreeSelectionFallback fallback = StateTreeSelectionFallback::None;
    StateTreeTransitionChangeTypeRules changeTypeTargetStateRule =
        StateTreeTransitionChangeTypeRules::Default;
    bool transitionEnabled = true;
};

} // namespace rocks
