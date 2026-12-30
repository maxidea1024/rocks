#pragma once

#include <AnimationGraph/AnimationSyncSettings.h>
#include <Core/Math/Vector2.h>

namespace rocks {

// 위치를 값으로 주는 블렌드 표본 하나의 이번 갱신이다(AnimationUpdateContext::Sample).
struct AnimationBlendSampleStep {
    // 축의 값이다. 축이 하나면 y는 쓰지 않는다. 유한해야 한다.
    Vec2 input;
    // 재생 위치다(0에서 1, 밖이면 자른다). 유한해야 한다.
    float position = 0.0f;
    // AnimationClipSampleStep과 같다.
    bool loop = true;
    bool advance = false;
    // 동기 그룹이다. 표본은 이끄는 역할만 받고, 다른 역할은 CanLead로 본다.
    AnimationSyncSettings sync;
};

} // namespace rocks
