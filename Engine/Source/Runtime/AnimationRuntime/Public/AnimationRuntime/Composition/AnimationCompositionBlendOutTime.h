#pragma once

#include <Base/Types.h>

namespace rocks {

// 자동 블렌드 아웃의 시간이다(Docs/Design/AnimationComposition 5.3절).
struct AnimationCompositionBlendOutTime {
    // 시작하는 경과 시간(초)이다.
    double startTime = 0.0;
    // 걸리는 시간(초)이다.
    double duration = 0.0;
};

} // namespace rocks
