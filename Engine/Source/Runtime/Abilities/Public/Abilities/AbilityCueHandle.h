#pragma once

#include <Base/Types.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// AbilitySystemComponent::AddCue로 켠 신호 하나를 가리킨다. 번호는 다시 쓰지 않는다.
struct AbilityCueHandle {
    friend constexpr bool operator==(const AbilityCueHandle&,
                                     const AbilityCueHandle&) noexcept = default;

    constexpr bool IsNull() const noexcept {
        return serial == 0;
    }

    ObjectHandle component{};
    uint64 serial = 0;
};

} // namespace rocks
