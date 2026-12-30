#pragma once

#include <Animation/AnimationClip.h>
#include <Core/Containers/Span.h>

namespace rocks {

// 타이밍을 구할 때 클립에서 읽는 값이다(Docs/Design/AnimationComposition 13.16.5절).
struct AnimationCompositionTimingClip {
    // 클립의 길이(초)와 배율(AnimationClip::rateScale)이다. 길이가 0이면 없는 클립이다.
    float length = 0.0f;
    float rateScale = 1.0f;
    Span<const ClipEvent> events{};
};

} // namespace rocks
