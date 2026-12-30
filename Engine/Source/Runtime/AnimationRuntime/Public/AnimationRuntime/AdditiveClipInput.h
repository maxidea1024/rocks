#pragma once

#include <Animation/AnimationClip.h>

namespace rocks {

class ClipBinding;
struct ClipPlayback;

// additive 클립 평가 입력이다(Docs/Design/AnimationRuntime 7.6.1절). 클립 에셋의 AdditiveSettings를
// 런타임이 풀어 채운다(basePoseClip ObjectRef → 기준 클립 연결·재생).
//
// 사용 예:
//   AdditiveClipInput input;
//   input.type = clip.additive.type;
//   input.basePose = clip.additive.basePose;
//   input.basePoseFrame = clip.additive.basePoseFrame;
//   input.baseBinding = &baseBinding;      // Scaled·Frame만
//   input.basePlayback = &basePlayback;
//   input.baseInterpolation = baseClip.interpolation;
//   input.baseRootMotion = baseClip.rootMotion;
//
// 수명: 가리키는 연결·재생은 이 입력을 쓰는 동안 살아 있다. 기준 클립 연결은 대상과 같은
// PoseSkeleton으로 만든 것이다.
struct AdditiveClipInput {
    AdditiveType type = AdditiveType::None;
    AdditiveBasePose basePose = AdditiveBasePose::None;
    // Frame·LocalFrame의 기준 프레임 번호다(범위 밖은 자른다, 음수면 유효하지 않다).
    int32 basePoseFrame = 0;
    // Scaled·Frame의 기준 클립이다(다른 종류는 보지 않는다).
    const ClipBinding* baseBinding = nullptr;
    const ClipPlayback* basePlayback = nullptr;
    // 기준 클립의 보간·root motion 설정이다(Scaled·Frame — LocalFrame은 대상 context 것을 쓴다).
    ClipInterpolation baseInterpolation = ClipInterpolation::Linear;
    RootMotionSettings baseRootMotion;
};

} // namespace rocks
