#pragma once

#include <Base/Types.h>

namespace rocks {

// 재생이 끝에 닿는 시간이다(Docs/Design/AnimationComposition 5.3절). 시작점부터의 경과
// 시간(초)이다.
struct AnimationCompositionEnd {
    // 끝에 닿는 시간이다.
    double endedAt = 0.0;
    // 이어질 섹션이 없는 마지막 섹션에 들어간 시간이다. 시작점이 이미 그 섹션이면 0이다.
    double lastSectionAt = 0.0;
};

} // namespace rocks
