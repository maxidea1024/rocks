#pragma once

#include <Base/Types.h>

namespace rocks {

// 실행 사건에서 일어난 일이다(UE EStateTreeTraceEventType — Docs/Design/StateTree 14.2절). 값은
// trace 기록에 남으므로 바꾸지 않고 뒤에만 더한다.
enum class StateTreeDebugEventType : uint8 {
    Unset,
    Entering,
    Entered,
    Exiting,
    Exited,
    Push,
    Pop,
    // 상태가 이번 선택의 끝(잎)으로 골라졌다.
    Selected,
    // 상태나 task가 끝났다.
    Completed,
    Ticked,
    Passed,
    Failed,
    // 평가하지 않고 정한 condition 결과다(StateTreeConditionEvaluationMode).
    ForcedSuccess,
    ForcedFailure,
    // binding의 소스를 읽지 못해 거짓이 된 condition이다.
    InternalForcedFailure,
    // 전환의 요청을 받아들였다.
    Requesting,
    // 전환이나 전환 task를 판정한다.
    Evaluating,
    // 고른 전환을 적용한다.
    Applying,
    TreeStarted,
    TreeStopped
};

} // namespace rocks
