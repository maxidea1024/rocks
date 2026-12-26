#pragma once

#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <StateTreeDebug/StateTreeRecordedEvent.h>

namespace rocks {

class StateTreeRecording;
class StateTreeTimeline;

// 사건 하나를 영어 한 줄로 out 뒤에 붙인다(UE FStateTreeTraceBaseEvent::ToFullString —
// Docs/Design/StateTree 14.6절). 이름을 모르는 번호는 `#3`으로 쓴다. 오류: 할당 실패.
//
//   State 'Chase' Entered
//   Task 'Move To' Ticked: Running
//   Transition 'Idle' -> 'Chase' Requesting (Normal)
//   Active states: Root.Chase
ROCKS_STATETREEDEBUG_API Result<void> DescribeStateTreeEvent(const StateTreeRecording& recording,
                                                             const StateTreeTimeline& timeline,
                                                             const StateTreeRecordedEvent& event,
                                                             StringBuilderBase& out) noexcept;

// enum 값의 이름이다. 모르는 값은 "Unknown"이다.
ROCKS_STATETREEDEBUG_API StringView StateTreeDebugName(StateTreeDebugEventType type) noexcept;
ROCKS_STATETREEDEBUG_API StringView StateTreeDebugName(StateTreeDebugPhase phase) noexcept;
ROCKS_STATETREEDEBUG_API StringView StateTreeDebugName(StateTreeRunStatus status) noexcept;
ROCKS_STATETREEDEBUG_API StringView
StateTreeDebugName(StateTreeTransitionPriority priority) noexcept;

} // namespace rocks
