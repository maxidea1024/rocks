#pragma once

#include <Base/Types.h>
#include <BehaviorTreeDebug/BehaviorTreeBreakpoint.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// 맞은 중단점이다. 화면은 component와 step을 골라 그 자리를 보여 준다.
struct BehaviorTreeBreakpointHit {
    BehaviorTreeBreakpoint breakpoint;
    // BehaviorTreeComponent다.
    ObjectHandle component;
    // BehaviorTreeStep::number다.
    uint64 step = 0;
    // BehaviorTreeStep::trees의 번호다.
    usize tree = 0;
};

} // namespace rocks
