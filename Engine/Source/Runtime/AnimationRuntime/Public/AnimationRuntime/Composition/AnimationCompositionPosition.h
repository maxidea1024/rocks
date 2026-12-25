#pragma once

#include <Base/Types.h>

namespace rocks {

// LocateAnimationComposition의 결과다(Docs/Design/AnimationComposition 5.1절).
struct AnimationCompositionPosition {
    uint32 section = 0;
    // 타임라인 위치(초)다.
    float position = 0.0f;
    // 이어질 섹션이 없는 끝(역재생이면 시작)에 닿아 머물러 있다.
    bool reachedEnd = false;
    // reachedEnd일 때 끝에 닿은 경과 시간(초)이다.
    double endedAt = 0.0;
};

} // namespace rocks
