#pragma once

#include <AnimationGraph/AnimationSyncSettings.h>
#include <Base/Types.h>

namespace rocks {

// 시간을 값으로 주는 클립 표본 하나의 이번 갱신이다(AnimationUpdateContext::Sample).
struct AnimationClipSampleStep {
    // AnimationGraphData::clips의 번호다.
    uint32 clip = 0;
    // 클립의 시간(초)이다. 클립의 길이로 자른다. 유한해야 한다.
    float seconds = 0.0f;
    // 참이면 지난 시간에서 가까운 쪽으로 간 것으로 본다. advance가 거짓이면 뜻이 없다.
    bool loop = true;
    // 참이면 지난 시간에서 이 시간까지 지나간 것으로 본다. 그 사이의 이벤트와 root motion이 나온다.
    // 처음이거나 다시 살아난 갱신에서는 지나간 것이 없다.
    bool advance = false;
    // 동기 그룹이다. 표본은 이끄는 역할만 받고, 다른 역할은 CanLead로 본다.
    AnimationSyncSettings sync;
};

} // namespace rocks
