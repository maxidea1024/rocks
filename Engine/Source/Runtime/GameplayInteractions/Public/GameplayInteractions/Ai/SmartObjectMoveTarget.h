#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// AI가 자리를 쓰기 전에 걸어갈 곳이다(Docs/Design/SmartObject 6.3절).
ROCKS_ENUM()
enum class SmartObjectMoveTarget : uint8 {
    // 걷지 않고 지금 자리에서 바로 쓴다.
    None,
    // 자리의 위치다.
    Slot,
    // 가장 가까운 쓸 수 있는 입구다. 들어갈 입구가 적혀 있지 않은 자리면 자리의 위치다.
    Entrance
};

} // namespace rocks
