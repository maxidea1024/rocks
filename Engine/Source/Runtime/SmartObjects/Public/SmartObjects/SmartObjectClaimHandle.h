#pragma once

#include <Meta/Annotations.h>
#include <SmartObjects/SmartObjectSlotHandle.h>
#include <SmartObjects/SmartObjectUserHandle.h>

namespace rocks {

// 자리 하나의 예약이다(UE FSmartObjectClaimHandle — Docs/Design/SmartObject 4.1절).
// SmartObjectSubsystem::ClaimSlot이 준다. 이것을 가진 쪽만 그 자리를 점유하고 풀 수 있다. 예약이
// 풀리거나 빼앗기면 무효가 되며, 유효한지는 SmartObjectSubsystem::IsClaimValid로 본다.
ROCKS_STRUCT(ScriptType)
struct SmartObjectClaimHandle {
    ROCKS_GENERATED_BODY()

    friend constexpr bool operator==(const SmartObjectClaimHandle&,
                                     const SmartObjectClaimHandle&) noexcept = default;

    constexpr bool IsSet() const noexcept {
        return slot.IsSet() && user.IsSet();
    }

    ROCKS_PROPERTY(Transient, ScriptReadOnly) SmartObjectSlotHandle slot;
    ROCKS_PROPERTY(Transient) SmartObjectUserHandle user;
};

} // namespace rocks
