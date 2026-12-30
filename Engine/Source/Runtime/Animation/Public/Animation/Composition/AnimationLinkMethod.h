#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 편집기에서 세그먼트가 바뀔 때 섹션이나 이벤트의 시간을 어떻게 고칠지다(UE EAnimLinkMethod —
// Docs/Design/AnimationComposition 13.4.3절). 재생은 읽지 않는다.
ROCKS_ENUM()
enum class AnimationLinkMethod : uint8 {
    // 시간을 그대로 둔다.
    Absolute = 0,
    // 세그먼트의 시작에서 떨어진 시간(초)을 지킨다.
    Relative = 1,
    // 세그먼트 안에서의 비율을 지킨다.
    Proportional = 2
};

} // namespace rocks
