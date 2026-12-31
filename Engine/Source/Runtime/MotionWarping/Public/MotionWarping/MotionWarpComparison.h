#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 잰 값을 견주는 방법이다(Docs/Design/MotionWarping 2.4절). 같으면 맞지 않은 것이다.
ROCKS_ENUM(ScriptType)
enum class MotionWarpComparison : uint8 {
    Less = 0,
    Greater = 1
};

} // namespace rocks
