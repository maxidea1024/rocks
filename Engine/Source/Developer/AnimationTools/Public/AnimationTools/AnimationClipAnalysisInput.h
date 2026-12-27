#pragma once

#include <Animation/AnimationClip.h>
#include <Core/Text/Name.h>

namespace rocks {

class Skeleton;
struct ClipPlayback;

// AnalyzeAnimationClip이 재는 클립이다(Docs/Design/AnimationBlend 10.4절).
//
// 수명: 가리키는 스켈레톤과 재생 자료는 부르는 동안 살아 있어야 한다.
struct AnimationClipAnalysisInput {
    const Skeleton* skeleton = nullptr;
    // 재생 자료다. 편집기가 연 클립에는 없으므로 BuildClipAnalysisPlayback으로 만든다.
    const ClipPlayback* playback = nullptr;
    // AnimationClip의 같은 이름 필드다.
    ClipInterpolation interpolation = ClipInterpolation::Linear;
    Name retargetSource;
    // 클립과 표본의 배율이다. 빠르기를 재는 함수가 둘을 곱한다.
    float clipRateScale = 1.0f;
    float sampleRateScale = 1.0f;
};

} // namespace rocks
