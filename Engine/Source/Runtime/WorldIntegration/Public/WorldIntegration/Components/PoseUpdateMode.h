#pragma once

#include <Base/Types.h>

namespace rocks {

// 스킨 메시가 pose를 계산하지 않는 Tick에 보이는 방식이다(Docs/Design/AnimationBudget 2.4절).
enum class PoseUpdateMode : uint8 {
    // 매 Tick 계산한다.
    EveryFrame = 0,
    // 계산한 pose 쪽으로 Tick마다 조금씩 옮긴다.
    Interpolate,
    // 다음 계산까지 그대로 둔다.
    Hold,
};

} // namespace rocks
