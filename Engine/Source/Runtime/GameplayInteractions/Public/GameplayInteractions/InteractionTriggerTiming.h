#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 상호작용 task가 event를 보내는 때다(UE EGameplayInteractionTaskTrigger — Docs/Design/SmartObject
// 6.5절).
ROCKS_ENUM()
enum class InteractionTriggerTiming : uint8 {
    OnEnter,
    OnExit,
    // 상태가 실패해 나올 때만이다.
    OnExitFailed,
    // 실패가 아닌 까닭으로 나올 때만이다.
    OnExitSucceeded
};

} // namespace rocks
