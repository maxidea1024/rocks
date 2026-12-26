#pragma once

#include <Base/Guid.h>
#include <StateTreeDebug/StateTreeBreakpointType.h>

namespace rocks {

// StateTreeRecorder에 거는 중단점 하나다(UE FStateTreeEditorBreakpoint — Docs/Design/StateTree
// 14.7절). id는 에셋이 저장하는 상태·task·전환의 id라, 다시 컴파일해도 같은 것을 가리킨다.
//
// 사용 예:
//   recorder.AddBreakpoint({chaseStateId, StateTreeBreakpointType::OnEnter});
struct StateTreeBreakpoint {
    Guid id;
    StateTreeBreakpointType type = StateTreeBreakpointType::OnEnter;

    friend constexpr bool operator==(const StateTreeBreakpoint&,
                                     const StateTreeBreakpoint&) noexcept = default;
};

} // namespace rocks
