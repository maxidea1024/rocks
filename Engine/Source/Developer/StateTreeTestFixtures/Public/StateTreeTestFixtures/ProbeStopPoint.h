#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::state_tree_fixture {

// 시험 노드가 실행 문맥 Stop을 부를 콜백이다(Docs/Design/StateTree 4.14절 — 미룬 Stop 시험).
ROCKS_ENUM()
enum class ProbeStopPoint : uint8 {
    None,
    EnterState,
    Tick,
    ExitState,
    StateCompleted,
    TriggerTransitions
};

} // namespace rocks::state_tree_fixture
