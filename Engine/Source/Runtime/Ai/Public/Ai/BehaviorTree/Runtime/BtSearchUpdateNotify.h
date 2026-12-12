#pragma once

#include <Ai/BehaviorTree/BehaviorTreeTypes.h>

namespace rocks {

// 탐색이 끝나면 보낼 instance 알림이다(UE FBehaviorTreeSearchUpdateNotify — 하위 트리 끝, AI2d).
struct BtSearchUpdateNotify {
    uint16 instanceIndex = 0;
    BtNodeResult result = BtNodeResult::Succeeded;
};

} // namespace rocks
