#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// FindSlotTask가 다른 자리를 고르는 방법이다(UE EGameplayInteractionSlotReferenceType —
// Docs/Design/SmartObject 6.5절).
ROCKS_ENUM()
enum class InteractionSlotLookup : uint8 {
    // 기준 자리의 SmartObjectSlotLink 가운데 태그가 맞는 첫 연결이다.
    LinkTag,
    // 자리 자신의 활동 태그가 맞는 첫 자리다. 기준 자리도 든다.
    ActivityTag
};

} // namespace rocks
