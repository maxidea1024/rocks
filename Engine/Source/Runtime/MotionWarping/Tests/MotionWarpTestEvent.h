#pragma once

#include <MotionWarping/MotionWarpWindowEnd.h>

namespace rocks::motion_warp_test {

// 구간에 일어난 일 하나다.
struct WindowEvent {
    uint32 step = 0;
    bool began = false;
    MotionWarpWindowEnd reason = MotionWarpWindowEnd::Reached;
};

} // namespace rocks::motion_warp_test
