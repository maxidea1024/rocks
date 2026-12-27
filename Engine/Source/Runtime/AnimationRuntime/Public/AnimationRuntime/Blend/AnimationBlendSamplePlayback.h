#pragma once

#include <AnimationRuntime/ClipTravel.h>

namespace rocks {

// 애니메이션 블렌드 재생에서 표본 하나의 이번 진행이다(AnimationBlendPlayer::Samples —
// Docs/Design/AnimationBlend 6.1절). 이벤트와 root motion은 지나간 구간에서, 자세는 구간의 끝에서
// 뽑는다.
struct AnimationBlendSamplePlayback {
    // AnimationBlendData::samples의 번호다.
    uint32 sample = 0;
    // 전체 가중이다. 본별 가중만 남은 표본은 0이다.
    float weight = 0.0f;
    // 이번 진행에서 클립을 지나간 구간이다. 멈춘 표본은 시작과 끝이 같다.
    ClipTravel travel;
    // 거짓이면 멈춘 표본이다. 한 장만 쓰거나 클립의 길이가 0이다.
    bool isMoving = false;
    // 이 구간의 이벤트를 낼 표본인지다(AnimationBlendData::eventMode).
    bool sendsEvents = false;
};

} // namespace rocks
