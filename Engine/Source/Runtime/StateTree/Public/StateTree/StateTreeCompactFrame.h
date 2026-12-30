#pragma once

#include <Base/Types.h>
#include <StateTree/StateTreeTypes.h>

namespace rocks {

// template frame 하나다(UE FCompactStateTreeFrame — Docs/Design/StateTree 3.7절 1). 부모 없는
// 상태가 frame 뿌리다.
struct StateTreeCompactFrame {
    StateTreeStateHandle rootState;
    // frame 안 상태들의 완료 mask uint32 수다.
    uint8 numberOfTasksStatusMasks = 0;
};

} // namespace rocks
