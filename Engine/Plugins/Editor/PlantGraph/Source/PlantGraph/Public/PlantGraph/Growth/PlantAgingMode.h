#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::plant {

// 늙은 가지가 없어지는 법이다(UE EPVAbscissionMode).
ROCKS_ENUM()
enum class PlantAgingMode : uint8 {
    // 정한 해가 지나면 떨어진다.
    Fall,
    // 해마다 삭아 약해지고 무게로 부러진다.
    Degrade
};

} // namespace rocks::plant
