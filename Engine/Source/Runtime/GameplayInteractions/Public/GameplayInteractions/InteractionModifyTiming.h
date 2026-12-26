#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 상호작용 task가 자리를 바꾸는 때다(UE EGameplayInteractionTaskModify — Docs/Design/SmartObject
// 6.5절).
ROCKS_ENUM()
enum class InteractionModifyTiming : uint8 {
    // 상태에 들어갈 때 바꾸고, 나올 때 되돌린다.
    OnEnterUndoOnExit,
    OnEnter,
    OnExit,
    // 상태가 실패해 나올 때만이다.
    OnExitFailed,
    // 실패가 아닌 까닭으로 나올 때만이다.
    OnExitSucceeded
};

} // namespace rocks
