#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 확인을 기다리는 능력이 받는 답이다(Docs/Design/Abilities 7.2절).
ROCKS_ENUM(ScriptType)
enum class ConfirmAnswer : uint8 {
    // AbilitySystemComponent::Confirm이다.
    Confirmed,
    // AbilitySystemComponent::CancelTargeting이다.
    Cancelled,
};

} // namespace rocks
