#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 예약의 우선순위다(UE ESmartObjectClaimPriority — Docs/Design/SmartObject 4.4절). 뒤의 값이 앞의
// 값으로 예약만 한 자리를 빼앗는다. 점유한 자리는 빼앗지 못한다.
ROCKS_ENUM(ScriptType)
enum class SmartObjectClaimPriority : uint8 {
    None,
    Low,
    BelowNormal,
    Normal,
    AboveNormal,
    High
};

} // namespace rocks
