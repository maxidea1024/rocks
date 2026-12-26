#pragma once

#include <Base/Types.h>

namespace rocks {

// 실행 사건이 무엇에 대한 것인지다(Docs/Design/StateTree 14.2절). 값은 trace 기록에 남으므로 바꾸지
// 않고 뒤에만 더한다.
enum class StateTreeDebugEventKind : uint8 {
    // 실행 하나의 시작과 끝이다(Push·Pop).
    Instance,
    // 갱신 단계의 시작과 끝이다(Push·Pop — phase와 state). 안에서 아무 일도 없던 단계는 내지
    // 않는다.
    Phase,
    State,
    Task,
    Evaluator,
    // 평가한 condition의 결과다.
    Condition,
    // condition이 상태 변화 콜백을 받았다.
    ConditionChange,
    Transition,
    // 상태의 utility 점수다(score).
    Utility,
    EventSent,
    EventConsumed,
    // 활성 경로가 바뀌었다(activeStates).
    ActiveStates
};

} // namespace rocks
