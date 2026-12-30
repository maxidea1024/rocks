#pragma once

#include <Meta/Annotations.h>
#include <StateTree/StateTreeTypes.h>

namespace rocks {

// 스크립트 task가 들어가고 나갈 때 받는 전환이다(UE FStateTreeTransitionResult 가운데 스크립트가
// 쓰는 것 — Docs/Design/StateTree 13.3절).
ROCKS_STRUCT(ScriptType)
struct StateTreeScriptTransition {
    ROCKS_GENERATED_BODY()

    // 상태가 새로 시작하거나 끝나면 Changed, 전환 뒤에도 이어지면 Sustained다.
    ROCKS_PROPERTY(ScriptReadOnly)
    StateTreeStateChangeType changeType = StateTreeStateChangeType::Changed;
    // 나갈 때, 지금까지의 tree 실행 상태다.
    ROCKS_PROPERTY(ScriptReadOnly)
    StateTreeRunStatus currentRunStatus = StateTreeRunStatus::Unset;
    ROCKS_PROPERTY(ScriptReadOnly)
    StateTreeTransitionPriority priority = StateTreeTransitionPriority::None;
};

} // namespace rocks
