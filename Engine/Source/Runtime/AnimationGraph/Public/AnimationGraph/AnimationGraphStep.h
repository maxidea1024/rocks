#pragma once

#include <AnimationGraph/AnimationGraphEventStep.h>
#include <Base/Types.h>

namespace rocks {

// 그래프 갱신 하나의 인자다(AnimationGraphInstance::Update — Docs/Design/AnimationGraph 14.4절).
struct AnimationGraphStep {
    // 흐른 시간(초)이다. 0 이상이고 유한하다.
    double deltaSeconds = 0.0;
    // 참이면 root motion을 뽑고, 평가할 때 그 클립의 root를 고정한다.
    bool extractRootMotion = false;
    // nullptr이면 이벤트를 모으지 않는다.
    const AnimationGraphEventStep* events = nullptr;
};

} // namespace rocks
