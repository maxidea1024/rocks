#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Meta/Annotations.h>
#include <SmartObjects/SmartObjectSlotHandle.h>

namespace rocks {

// 자리의 입구 하나, 또는 자리 자신이다(UE FSmartObjectSlotEntranceHandle —
// Docs/Design/SmartObject 5.3절). SmartObjectSubsystem::UpdateEntrance로 같은 입구를 다시 확인한다.
// 객체 없이 찾은 것(QueryEntrances)은 slot.object가 비고 slot.slot만 있다.
ROCKS_STRUCT(ScriptType)
struct SmartObjectEntranceHandle {
    ROCKS_GENERATED_BODY()

    // entrance가 이 값이면 자리 자신이다.
    static constexpr uint32 SlotItself = NumericLimits<uint32>::Max();

    friend constexpr bool operator==(const SmartObjectEntranceHandle&,
                                     const SmartObjectEntranceHandle&) noexcept = default;

    constexpr bool IsSet() const noexcept {
        return slot.IsSet();
    }

    constexpr bool IsSlotItself() const noexcept {
        return entrance == SlotItself;
    }

    ROCKS_PROPERTY(Transient) SmartObjectSlotHandle slot;
    // SmartObjectTemplate::Slot::entrances의 번호다.
    ROCKS_PROPERTY(Transient) uint32 entrance = SlotItself;
};

} // namespace rocks
