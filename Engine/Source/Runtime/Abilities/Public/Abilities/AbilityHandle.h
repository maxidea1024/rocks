#pragma once

#include <Base/Types.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// 받은 능력 하나를 가리킨다(UE FGameplayAbilitySpecHandle — Docs/Design/Abilities 6.3절). 번호는
// 다시 쓰지 않으므로 뺀 능력의 handle은 아무것도 가리키지 않는다. 살아 있는지는
// AbilitySystemComponent::HasAbility로 본다.
struct AbilityHandle {
    friend constexpr bool operator==(const AbilityHandle&, const AbilityHandle&) noexcept = default;

    // 한 번도 정하지 않은 handle이다.
    constexpr bool IsNull() const noexcept {
        return serial == 0;
    }

    // 능력을 받은 AbilitySystemComponent다.
    ObjectHandle component{};
    uint64 serial = 0;
};

} // namespace rocks
