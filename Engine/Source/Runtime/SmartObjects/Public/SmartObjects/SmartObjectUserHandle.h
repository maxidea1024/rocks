#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 예약 하나의 사용자 번호다(UE FSmartObjectUserHandle — Docs/Design/SmartObject 4.1절). 예약할
// 때마다 새로 준다. 같은 자리를 다음에 예약한 쪽과 섞이지 않게 한다.
ROCKS_STRUCT(ScriptType)
struct SmartObjectUserHandle {
    ROCKS_GENERATED_BODY()

    friend constexpr bool operator==(const SmartObjectUserHandle&,
                                     const SmartObjectUserHandle&) noexcept = default;

    constexpr bool IsSet() const noexcept {
        return value != 0;
    }

    // 0은 빈 값이다.
    ROCKS_PROPERTY(Transient) uint32 value = 0;
};

} // namespace rocks
