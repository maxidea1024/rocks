#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 상호작용이 tree의 끝보다 먼저 멈춘 까닭이다(UE EGameplayInteractionAbortReason —
// Docs/Design/SmartObject 6.2절).
ROCKS_ENUM(ScriptType)
enum class InteractionAbortReason : uint8 {
    // 중단되지 않았다.
    None,
    // 쓰는 쪽이 멈췄다(UE ExternalAbort). 예: AI가 다른 일을 하러 간다.
    External,
    // 자리가 없어지거나 빼앗겼다(UE InternalAbort).
    SlotInvalidated
};

} // namespace rocks
