#pragma once

#include <Base/Types.h>
#include <Core/Text/Name.h>

namespace rocks {

// 마지막 갱신에서 가중이 있던 상태 하나다(AnimationGraphTrace::states).
struct AnimationTracedState {
    // AnimationGraphTrace::machines의 번호다.
    uint32 machine = 0;
    // 상태 기계 안의 번호다.
    uint32 state = 0;
    Name name;
    // 상태 기계 안에서 차지한 비율이다.
    float weight = 0.0f;
};

} // namespace rocks
