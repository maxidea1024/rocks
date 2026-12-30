#pragma once

#include <Base/Types.h>

namespace rocks {

// 능력 입력 표에서 액션이 하는 일이다(Docs/Design/Abilities 6.7절).
enum class AbilityInputUse : uint8 {
    // 항목의 태그를 누른다(AbilityInputMap::entries).
    Ability,
    // 조준을 확인한다(confirmAction — AbilitySystemComponent::Confirm).
    Confirm,
    // 조준을 취소한다(cancelAction — AbilitySystemComponent::CancelTargeting).
    Cancel,
};

} // namespace rocks
