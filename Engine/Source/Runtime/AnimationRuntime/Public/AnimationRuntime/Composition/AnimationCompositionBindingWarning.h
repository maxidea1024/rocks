#pragma once

#include <AnimationRuntime/ClipBindingWarning.h>

namespace rocks {

// 컴포지션 연결에서 나온 클립 하나의 경고다(Docs/Design/AnimationComposition 4.5절).
struct AnimationCompositionBindingWarning {
    // AnimationCompositionData::clips의 번호다.
    uint32 clip = 0;
    ClipBindingWarning warning;
};

} // namespace rocks
