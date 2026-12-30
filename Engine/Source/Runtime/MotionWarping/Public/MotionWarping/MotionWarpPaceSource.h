#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 오차를 고치는 빠르기를 정하는 것이다(Docs/Design/MotionWarping 3.8절).
ROCKS_ENUM()
enum class MotionWarpPaceSource : uint8 {
    // 애니메이션의 움직임을 따라간다. 제자리이거나 갔다가 돌아오면 Easing이다.
    Automatic = 0,
    // easing의 곡선을 따른다.
    Easing = 1,
    // 애니메이션이 지나간 길이에 비례한다.
    PathLength = 2,
    // 애니메이션이 돈 각에 비례한다.
    TurnedAngle = 3,
    // 고치지 않는다.
    None = 4
};

} // namespace rocks
