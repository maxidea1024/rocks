#pragma once

#include <MotionWarping/MotionWarpWindowEnd.h>
#include <MotionWarpingWorld/MotionWarpWindowInfo.h>

namespace rocks::detail {

// 아직 내지 않은 알림 하나다. 구간의 값을 복사해 두므로 재생이 없어진 뒤에 내도 된다.
struct MotionWarpNotice {
    MotionWarpWindowInfo window;
    bool isBegin = false;
    // isBegin이면 뜻이 없다.
    MotionWarpWindowEnd reason = MotionWarpWindowEnd::Reached;
};

} // namespace rocks::detail
