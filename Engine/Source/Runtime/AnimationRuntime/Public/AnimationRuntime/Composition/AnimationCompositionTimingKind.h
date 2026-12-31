#pragma once

#include <Base/Types.h>

namespace rocks {

// 타이밍 하나가 무엇이 일어나는 것인지다(Docs/Design/AnimationComposition 13.16.5절).
enum class AnimationCompositionTimingKind : uint8 {
    // 시점 이벤트다.
    Event,
    // 구간 이벤트의 시작과 끝이다.
    EventBegin,
    EventEnd,
    Section
};

} // namespace rocks
