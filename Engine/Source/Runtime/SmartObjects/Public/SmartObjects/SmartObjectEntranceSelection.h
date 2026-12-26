#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 우선순위가 같은 입구를 고르는 순서다(UE FSmartObjectSlotEntrySelectionMethod —
// Docs/Design/SmartObject 5.3절).
ROCKS_ENUM(ScriptType)
enum class SmartObjectEntranceSelection : uint8 {
    // 정의에 적힌 순서다.
    First,
    // 찾는 위치에서 가까운 것부터다.
    NearestToSearchLocation
};

} // namespace rocks
