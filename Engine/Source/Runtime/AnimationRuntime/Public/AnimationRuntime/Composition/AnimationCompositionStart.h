#pragma once

#include <Base/Types.h>

namespace rocks {

class AnimationCompositionStretch;

// 위치 계산의 시작점이다(Docs/Design/AnimationComposition 5.1절). 배율, 위치, 연결을 바꾸면 그
// 순간의 섹션과 위치로 새로 만든다.
struct AnimationCompositionStart {
    uint32 section = 0;
    // 타임라인 위치(초)다. section의 범위 안(양 끝 포함)이어야 한다.
    float position = 0.0f;
    // 재생 배율 × AnimationComposition::rateScale이다(유한). 음수면 역재생이고, 0이면 움직이지 않고
    // 끝에도 닿지 않는다.
    float rate = 1.0f;
    // 시간 늘이기다(5.5절). rate로 만든 것이어야 하고 이 값을 쓰는 동안 살아 있어야 한다. 비어
    // 있으면 모든 구간의 빠르기가 같다.
    // rate가 0이면 읽지 않는다.
    const AnimationCompositionStretch* stretch = nullptr;
};

} // namespace rocks
