#pragma once

#include <Animation/Blend/AnimationBlendAxis.h>
#include <Animation/Blend/AnimationBlendSample.h>
#include <AnimationTools/AnimationBlendDraftClip.h>
#include <Core/Containers/Span.h>

namespace rocks {

// 블렌드 초안이 읽는 값이다(Docs/Design/AnimationBlend 10.3.1절).
struct AnimationBlendDraftInput {
    Span<const AnimationBlendAxis> axes{};
    Span<const AnimationBlendSample> samples{};
    // AnimationBlend::clips와 같은 순서다.
    Span<const AnimationBlendDraftClip> clips{};
    // AnimationBlend::useGrid다. 참이면 눈금 수의 상한이 AnimationBlendMaxGridDivisions다.
    bool useGrid = false;
};

} // namespace rocks
