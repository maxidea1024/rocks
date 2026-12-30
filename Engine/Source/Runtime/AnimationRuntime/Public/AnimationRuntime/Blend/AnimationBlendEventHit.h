#pragma once

#include <AnimationRuntime/ClipEventHit.h>

namespace rocks {

// 애니메이션 블렌드의 진행에 걸린 클립 이벤트 하나다(ExtractAnimationBlendEvents).
struct AnimationBlendEventHit {
    // AnimationBlendData::clips의 번호다. event.eventIndex는 이 클립의 이벤트 번호다.
    uint32 clip = 0;
    ClipEventHit event;
};

} // namespace rocks
