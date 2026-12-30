#pragma once

#include <MotionWarping/MotionWarpEventSettings.h>
#include <MotionWarping/RootMotionScaleEventSettings.h>

namespace rocks {

// 타임라인의 한 구간이다. warp와 scale 가운데 하나만 있다.
struct MotionWarpWindow {
    // 타임라인 초다. start < end다. start를 지나는 순간 들어가고 end에 닿으면 나온다.
    float start = 0.0f;
    float end = 0.0f;
    const MotionWarpEventSettings* warp = nullptr;
    const RootMotionScaleEventSettings* scale = nullptr;
};

} // namespace rocks
