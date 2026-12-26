#pragma once

#include <MotionWarping/MotionWarpTargetPose.h>
#include <Core/Optional.h>
#include <MotionWarping/MotionWarpGoal.h>
#include <MotionWarping/MotionWarpWindow.h>
#include <MotionWarping/MotionWarpWindowState.h>

namespace rocks {

// 한 번의 진행에서 구간 하나를 계산하는 데 드는 것이다. window와 target은 읽고 state는 고치고
// goal은 적는다.
struct MotionWarpStep {
    MotionWarpWindow window;
    MotionWarpTargetPose target;
    MotionWarpWindowState state;
    // 이번 진행에서 마지막으로 맞춘 자리다. 맞추지 않았으면 비어 있다. 높이는 ignoreHeight와
    // 상관없이 목표의 높이다.
    Optional<MotionWarpGoal> goal;
};

} // namespace rocks
