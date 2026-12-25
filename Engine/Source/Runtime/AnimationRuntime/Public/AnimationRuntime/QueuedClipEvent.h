#pragma once

#include <Base/Types.h>

namespace rocks {

// queue에 들어간 클립 이벤트 하나다(Docs/Design/AnimationRuntime 8.2절, UE
// FAnimNotifyEventReference). source는 이벤트 배열의 주인(클립 에셋 등) 식별자이고, source와
// eventIndex가 같으면 같은 이벤트다. reachedEnd는 이번 구간에서 끝에 닿았는지, isState는 구간
// 이벤트(duration > 0)인지다. source가 가리키는 것의 수명은 호출자가 지킨다.
struct QueuedClipEvent {
    const void* source = nullptr;
    uint32 eventIndex = 0;
    bool reachedEnd = false;
    bool isState = false;
    // 비활성 가지에서만 나왔는지다(ClipEventFilterContext::inactive). 활성인 재생도 같은 구간
    // 이벤트를 냈으면 거짓이다.
    bool fromInactive = false;
};

} // namespace rocks
