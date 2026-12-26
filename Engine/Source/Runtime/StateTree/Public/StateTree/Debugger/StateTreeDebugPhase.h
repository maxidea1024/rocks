#pragma once

#include <Base/Types.h>

namespace rocks {

// 실행 사건이 일어난 단계다(UE EStateTreeUpdatePhase — Docs/Design/StateTree 14.2절). 값은 trace
// 기록에 남으므로 바꾸지 않고 뒤에만 더한다.
enum class StateTreeDebugPhase : uint8 {
    Unset,
    StartTree,
    StopTree,
    StartGlobalTasks,
    StopGlobalTasks,
    TickStateTree,
    TickTransitions,
    TriggerTransitions,
    ApplyTransitions,
    TickingGlobalTasks,
    TickingTasks,
    EnterStates,
    ExitStates,
    StateCompleted,
    StateSelection,
    TrySelectBehavior,
    EnterConditions,
    TransitionConditions,
    EvaluateUtility
};

} // namespace rocks
