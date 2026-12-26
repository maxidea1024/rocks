#pragma once

#include <Base/Types.h>
#include <StateTreeDebug/StateTreeBreakpoint.h>

namespace rocks {

// 맞은 중단점이다(UE FStateTreeDebugger::FHitBreakpoint). 화면은 instance를 고르고 worldTime으로
// 옮기면 그 자리를 보여 준다.
struct StateTreeBreakpointHit {
    StateTreeBreakpoint breakpoint;
    // StateTreeDebugEvent::instance다.
    uint64 instance = 0;
    double worldTime = 0.0;
};

} // namespace rocks
