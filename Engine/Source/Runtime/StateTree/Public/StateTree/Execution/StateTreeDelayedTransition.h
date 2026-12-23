#pragma once

#include <Base/Types.h>
#include <StateTree/Execution/StateTreeSharedEvent.h>
#include <StateTree/StateTreeTypes.h>

namespace rocks {

// 시간이 지나기를 기다리는 전환이다(UE FStateTreeTransitionDelayedState — Docs/Design/StateTree
// 9.11절). StateTreeInstanceData가 넣은 순서로 가진다.
struct StateTreeDelayedTransition {
    // 전환을 가진 활성 상태의 id다. 그 상태가 활성에서 빠지면 이 칸도 사라진다.
    uint32 stateId = 0;
    // template 전환 번호다.
    StateTreeIndex16 transition;
    // 남은 시간(초)이다.
    float timeLeft = 0.0f;
    // 지연을 시작하게 한 event다(OnEvent 전환만). 대기열이 비워진 뒤에도 이 전환이 쓴다.
    StateTreeSharedEvent event;
    // 지금 판정에서 시간이 다 된 칸이다. 판정 끝에 쓰였는지와 상관없이 지운다(SRD67).
    bool expired = false;
};

} // namespace rocks
