#pragma once

#include <Base/Types.h>

namespace rocks {

// 한 섹션 안에서 지나간 부분이다(Docs/Design/AnimationComposition 5.2절).
struct AnimationCompositionRange {
    uint32 section = 0;
    // 타임라인 위치(초)다. 역재생이면 begin > end다.
    float begin = 0.0f;
    float end = 0.0f;
    // begin에 있던 경과 시간(초)이다.
    double elapsedAtBegin = 0.0;
};

} // namespace rocks
