#pragma once

#include <Base/Types.h>

namespace rocks {

// 중단점이 맞는 때다(UE EStateTreeBreakpointType — Docs/Design/StateTree 14.7절).
enum class StateTreeBreakpointType : uint8 {
    // 상태나 task에 들어간 뒤다.
    OnEnter,
    // 상태나 task에서 나간 뒤다.
    OnExit,
    // 전환을 적용하기 직전이다. 아직 상태를 나가지 않았다.
    OnTransition
};

} // namespace rocks
