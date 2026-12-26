#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 자리에 들어갈 위치를 찾는지 나올 위치를 찾는지다(UE ESmartObjectSlotNavigationLocationType —
// Docs/Design/SmartObject 5.3절).
ROCKS_ENUM(ScriptType)
enum class SmartObjectLocationType : uint8 {
    Entry,
    Exit
};

} // namespace rocks
