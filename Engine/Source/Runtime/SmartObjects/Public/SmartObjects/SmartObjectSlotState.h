#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 자리의 상태다(UE ESmartObjectSlotState — Docs/Design/SmartObject 4.2절). 켜짐과는 따로다.
ROCKS_ENUM(ScriptType)
enum class SmartObjectSlotState : uint8 {
    // 비어 있다.
    Free,
    // 예약했다. 사용자가 오는 중이다.
    Claimed,
    // 사용자가 쓰고 있다.
    Occupied
};

} // namespace rocks
