#pragma once

#include <Ai/BehaviorTree/BehaviorTreeTypes.h>

namespace rocks {

// composite 기반 special memory다(UE FBTCompositeMemory — Docs/Design/AiRuntime 4.7절, AID17). UE는
// instance memory 앞부분(int8)이고 Rocks는 special memory(int16 — 가지 255)다.
struct BtCompositeMemory {
    // 지금 실행 중인 가지 번호다(처음은 BtChildNotInitialized).
    int16 currentChild = static_cast<int16>(BtChildNotInitialized);
    // 다음 고르기를 대신할 가지 번호다(UE OverrideChild — SetChildOverride).
    int16 overrideChild = static_cast<int16>(BtChildNotInitialized);
};

} // namespace rocks
