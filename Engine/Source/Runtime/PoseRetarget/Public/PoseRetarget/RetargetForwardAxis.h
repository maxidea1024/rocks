#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 리타깃 pose에서 메시의 앞이 향하는 component 축이다(Docs/Design/PoseRetarget 4.2절). 옆은
// 앞 × 위이고, 앞이 +Y이면 +X다.
ROCKS_ENUM()
enum class RetargetForwardAxis : uint8 {
    PositiveX,
    PositiveY,
    NegativeX,
    NegativeY,
};

} // namespace rocks
