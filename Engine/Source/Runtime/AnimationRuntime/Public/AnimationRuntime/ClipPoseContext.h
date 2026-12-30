#pragma once

#include <Animation/AnimationClip.h>

namespace rocks {

// EvaluateClipPose의 재생 값이다(Docs/Design/AnimationRuntime 5.2절, UE FAnimExtractContext 일부).
struct ClipPoseContext {
    // 클립 시간(초)이다. 0 이하는 첫 키, 길이 이상은 마지막 키다. 반복·역재생 접기는 호출자다.
    double seconds = 0.0;
    // 키 사이 보간 방식이다(클립 값 또는 덮어쓰기 — UE InterpolationOverride).
    ClipInterpolation interpolation = ClipInterpolation::Linear;
    // 클립의 root motion 설정이다.
    RootMotionSettings rootMotion;
    // root motion을 뽑는 재생이면 참이다(UE bExtractRootMotion). 참이고 rootMotion.enable이면
    // root를 고정한다.
    bool extractRootMotion = false;
};

} // namespace rocks
