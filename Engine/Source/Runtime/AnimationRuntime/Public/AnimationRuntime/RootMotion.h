#pragma once

#include <AnimationRuntime/ClipPoseContext.h>
#include <Core/Math/Transform.h>

namespace rocks {

class ClipBinding;
struct ClipPlayback;

// 클립 시간 startSeconds → endSeconds 사이의 root 이동(component 공간)이다(Docs/Design/
// AnimationRuntime 6.1절, UE UAnimSequence::ExtractRootMotionFromRange).
//
// 두 시간의 root 트랙 표본(리타깃 없음, context.interpolation — 트랙이 없으면 스켈레톤 기준 root)을
// context.rootMotion.useNormalizedScale이면 scale 1로 두고, 스켈레톤 기준 root의 역으로 component
// 공간에 옮긴 뒤 끝을 시작 기준 상대 변환으로 돌려준다. rootMotion.enable은 보지 않는다(부르는 쪽이
// 본다). context.seconds는 쓰지 않는다. additive 클립(scale이 차이값)은 아직 다루지 않는다 — AR4가
// scale 보정(UE IsValidAdditive 분기)을 더하기 전에는 additive 클립에 부르지 않는다.
//
// 인자: binding은 playback으로 만든 것이다(트랙 수 ROCKS_ASSERT). 할당하지 않는다.
ROCKS_ANIMATIONRUNTIME_API Transform3f ExtractRootMotionFromRange(
    const ClipBinding& binding, const ClipPlayback& playback, double startSeconds,
    double endSeconds, const ClipPoseContext& context) noexcept;

// context.seconds에서 deltaSeconds만큼 재생한 동안의 root 이동이다(Docs/Design/AnimationRuntime
// 6.2절, UE UAnimSequence::ExtractRootMotion). 클립 끝(역재생이면 시작)을 넘으면 looping일 때
// 반대쪽 끝에서 이어 조각을 누적하고, 아니면 끝에서 멈춘다.
//
// 사용 예(CM7 tick — 이번 프레임 재생 시작 위치와 delta):
//   ClipPoseContext context;
//   context.seconds = previousTime;
//   context.interpolation = clip.interpolation;
//   context.rootMotion = clip.rootMotion;
//   const Transform3f moved = ExtractRootMotion(binding, playback, context, delta, clip.loop);
//
// 결과: delta가 0이거나 클립 길이가 0 이하면 항등이다(UE는 길이 0 반복에서 끝나지 않는다). 시작
// 위치가 [0, 길이] 밖이면 먼저 자른다. 계약: delta는 유한하고 반복 넘김은 1024조각 이하다
// (ROCKS_ASSERT — 넘으면 거기서 멈춘다).
// 할당하지 않는다.
ROCKS_ANIMATIONRUNTIME_API Transform3f ExtractRootMotion(const ClipBinding& binding,
                                                         const ClipPlayback& playback,
                                                         const ClipPoseContext& context,
                                                         double deltaSeconds,
                                                         bool looping) noexcept;

} // namespace rocks
