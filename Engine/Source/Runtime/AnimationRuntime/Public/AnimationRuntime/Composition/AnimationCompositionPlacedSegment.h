#pragma once

#include <Base/Types.h>

namespace rocks {

// 타임라인 위에 놓인 세그먼트 하나다(Docs/Design/AnimationComposition 4.2절). 에셋의 세그먼트에
// 타임라인 시작과 길이를 미리 구해 더한 값이다.
struct AnimationCompositionPlacedSegment {
    // AnimationCompositionData::clips의 번호다.
    uint32 clip = 0;
    uint32 loopCount = 1;
    // 클립에서 쓰는 범위(클립 시간 기준 초)다. 끝은 클립 길이를 허용 오차만큼 넘을 수 있으므로
    // 평가할 때 자른다.
    float clipStartTime = 0.0f;
    float clipEndTime = 0.0f;
    // 타임라인 1초에 클립이 움직이는 시간이다(클립 rateScale × playRate — 0이 아니다). 음수면
    // 거꾸로 재생한다.
    double rate = 1.0;
    // 타임라인 시작과 길이(초)다. 길이는 반복을 모두 더한 값이다.
    double start = 0.0;
    double length = 0.0;
};

} // namespace rocks
