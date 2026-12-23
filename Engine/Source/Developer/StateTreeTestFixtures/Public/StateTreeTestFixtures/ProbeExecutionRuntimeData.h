#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::state_tree_fixture {

// probe 노드의 실행 runtime data다(Docs/Design/StateTree 10.8절). 노드가 콜백마다 count를 하나
// 올린다(ProbeTask는 EnterState·Tick·ExitState만).
ROCKS_STRUCT()
struct ProbeExecutionRuntimeData {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Test") int32 count = 0;
};

} // namespace rocks::state_tree_fixture
