#pragma once

#include <MotionWarping/MotionWarpTargetPose.h>
#include <MotionWarping/MotionWarpWindow.h>
#include <MotionWarping/MotionWarpWindowState.h>

namespace rocks {

// 한 번의 진행에서 구간 하나를 계산하는 데 드는 것이다. window와 target은 읽고 state는 고친다.
struct MotionWarpStep {
    MotionWarpWindow window;
    MotionWarpTargetPose target;
    MotionWarpWindowState state;
};

} // namespace rocks
