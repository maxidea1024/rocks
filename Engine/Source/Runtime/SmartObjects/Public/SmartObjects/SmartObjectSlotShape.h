#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 레벨 에디터가 자리를 그리는 모양이다(UE ESmartObjectSlotShape — Docs/Design/SmartObject 8.2절).
ROCKS_ENUM()
enum class SmartObjectSlotShape : uint8 {
    Circle,
    Rectangle
};

} // namespace rocks
