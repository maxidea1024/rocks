#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// ModifySlotTagTask가 태그에 하는 일이다(UE EGameplayInteractionModifyGameplayTagOperation —
// Docs/Design/SmartObject 6.5절).
ROCKS_ENUM()
enum class InteractionTagOperation : uint8 {
    Add,
    Remove
};

} // namespace rocks
