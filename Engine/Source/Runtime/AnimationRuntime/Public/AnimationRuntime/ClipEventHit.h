#pragma once

#include <Base/Types.h>

namespace rocks {

// 재생 구간에 걸린 클립 이벤트 하나다(Docs/Design/AnimationRuntime 8.1절, UE
// FAnimNotifyEventReference + FAnimNotifyEndDataContext). eventIndex는 이벤트 배열 번호이고,
// reachedEnd는 이 구간에서 이벤트 끝(역재생이면 시작)에 닿았는지다.
struct ClipEventHit {
    uint32 eventIndex = 0;
    bool reachedEnd = false;
};

} // namespace rocks
