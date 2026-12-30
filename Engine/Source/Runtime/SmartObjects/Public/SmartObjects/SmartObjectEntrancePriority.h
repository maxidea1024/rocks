#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 입구를 고르는 우선순위다(UE ESmartObjectEntrancePriority — Docs/Design/SmartObject 5.1절). 뒤의
// 값을 먼저 고르고, 거리보다 먼저 본다.
ROCKS_ENUM(ScriptType)
enum class SmartObjectEntrancePriority : uint8 {
    Lowest,
    Lower,
    Low,
    BelowNormal,
    Normal,
    AboveNormal,
    High,
    Higher,
    Highest
};

} // namespace rocks
