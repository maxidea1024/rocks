#pragma once

#include <Base/Types.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// 붙어 있는 효과 하나를 가리킨다(UE FActiveGameplayEffectHandle — Docs/Design/Abilities 4.3절).
// 번호는 다시 쓰지 않으므로 끝난 효과의 handle은 아무것도 가리키지 않는다. 살아 있는지는
// AbilitySystemComponent::HasEffect로 본다.
struct AbilityEffectHandle {
    friend constexpr bool operator==(const AbilityEffectHandle&,
                                     const AbilityEffectHandle&) noexcept = default;

    // 한 번도 정하지 않은 handle이다. 즉시 효과의 결과도 이렇다.
    constexpr bool IsNull() const noexcept {
        return serial == 0;
    }

    // 효과가 붙은 AbilitySystemComponent다.
    ObjectHandle component{};
    uint64 serial = 0;
};

} // namespace rocks
