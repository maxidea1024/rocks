#pragma once

#include <Core/Text/Name.h>

namespace rocks {

// 갱신한 슬롯 노드 하나가 결과의 root motion에서 차지하는
// 비율이다(AnimationGraphInstance::SlotShares).
struct AnimationGraphSlotShare {
    Name slot;
    // 0에서 1이다. 슬롯 안에서 재생들이 나누는 비율은 들어 있지 않다.
    float rootMotion = 0.0f;
};

} // namespace rocks
