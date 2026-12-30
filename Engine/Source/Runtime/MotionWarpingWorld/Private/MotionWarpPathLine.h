#pragma once

#include <Core/Math/Vector3.h>

namespace rocks::detail {

// 한 번의 진행이 지난 길이다. 메시의 World 자리를 잇는다(Docs/Design/MotionWarping 4.5절).
struct MotionWarpPathLine {
    // 구간에 들어선 뒤로 애니메이션을 그대로 따라갔을 때다.
    Vec3d animatedStart;
    Vec3d animatedEnd;
    // 실제로 있던 자리에서 고친 움직임이 가려던 자리까지다.
    Vec3d warpedStart;
    Vec3d warpedEnd;
    // 진행한 게임 시간의 초다.
    double seconds = 0.0;
};

} // namespace rocks::detail
