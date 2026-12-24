#pragma once

#include <Base/Types.h>

namespace rocks {

// RepeatTask가 부르는 한 번이다.
struct RepeatStep {
    // 0부터 센다.
    uint32 index = 0;
    bool isLast = false;
};

} // namespace rocks
