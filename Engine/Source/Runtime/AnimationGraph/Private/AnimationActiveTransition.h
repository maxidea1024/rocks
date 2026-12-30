#pragma once

#include <Base/Types.h>

namespace rocks {

// 상태 기계에서 진행 중인 전이 하나다(Docs/Design/AnimationGraph 16.9절).
struct AnimationActiveTransition {
    // 상태의 번호다.
    uint32 from = 0;
    uint32 to = 0;
    // 전이의 번호다.
    uint32 transition = 0;
    // 흐른 시간과, 줄인 뒤의 섞는 시간(초)이다.
    double elapsed = 0.0;
    double seconds = 0.0;
    // 지난 시간의 비율과, 거기에 곡선을 적용한 것이다.
    float ratio = 0.0f;
    float alpha = 0.0f;
};

} // namespace rocks
