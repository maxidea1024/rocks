#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>
#include <SmartObjects/SmartObjectHandle.h>

namespace rocks {

// 실행 중인 Smart Object의 자리 하나다(UE FSmartObjectSlotHandle — Docs/Design/SmartObject 4.1절).
ROCKS_STRUCT(ScriptType)
struct SmartObjectSlotHandle {
    ROCKS_GENERATED_BODY()

    friend constexpr bool operator==(const SmartObjectSlotHandle&,
                                     const SmartObjectSlotHandle&) noexcept = default;

    constexpr bool IsSet() const noexcept {
        return object.IsSet();
    }

    ROCKS_PROPERTY(Transient, ScriptReadOnly, ScriptName = "SmartObject") SmartObjectHandle object;
    // 정의의 자리 번호다.
    ROCKS_PROPERTY(Transient) uint16 slot = 0;
};

} // namespace rocks
