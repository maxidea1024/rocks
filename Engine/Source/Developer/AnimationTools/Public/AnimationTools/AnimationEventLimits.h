#pragma once

namespace rocks {

// 구간 이벤트의 끝을 옮길 때의 한도다(Docs/Design/AnimationComposition 13.16.3절).
struct AnimationEventLimits {
    // 타임라인의 길이(초)다. 0 이하면 끝을 막지 않는다.
    double length = 0.0;
    // 눈금 한 프레임(초)이다. 유한하고 0보다 크다. 구간은 이보다 짧아지지 않는다.
    double frame = 0.0;
};

} // namespace rocks
