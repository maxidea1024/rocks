#pragma once

#include <AnimationRuntime/ClipPoseContext.h>
#include <AnimationRuntime/ClipTravel.h>
#include <Core/Math/Transform.h>

namespace rocks {

class ClipBinding;
struct AdditiveClipInput;
struct ClipPlayback;

// 클립 시간 seconds에서 component가 따라가는 root의 변환이다. 스켈레톤 기준 root를 뺀 값이고,
// ExtractRootMotionFromRange(a, b)는 b의 이 변환을 a의 이 변환 기준으로 본 것이다. 기준 root 뒤에
// 이 변환을 이으면 root 본의 component 공간 변환이다.
//
// 사용 예(어떤 순간의 본이 root에서 얼마나 떨어져 있는지):
//   const Transform3f root = ExtractRootTransform(binding, playback, seconds, context);
//   const Transform3f handInRoot = hand.RelativeToDiscardShear(root);
//
// 인자와 rootMotion.enable을 보지 않는 것은 ExtractRootMotionFromRange와 같다. 할당하지 않는다.
ROCKS_ANIMATIONRUNTIME_API Transform3f ExtractRootTransform(
    const ClipBinding& binding, const ClipPlayback& playback, double seconds,
    const ClipPoseContext& context, const AdditiveClipInput* additive = nullptr) noexcept;

// 클립 시간 startSeconds → endSeconds 사이의 root 이동(component 공간)이다(Docs/Design/
// AnimationRuntime 6.1절, UE UAnimSequence::ExtractRootMotionFromRange).
//
// 두 시간의 root 트랙 표본(리타깃 없음, context.interpolation — 트랙이 없으면 스켈레톤 기준 root)을
// context.rootMotion.useNormalizedScale이면 scale 1로 두고, 스켈레톤 기준 root의 역으로 component
// 공간에 옮긴 뒤 끝을 시작 기준 상대 변환으로 돌려준다. rootMotion.enable은 보지 않는다(부르는 쪽이
// 본다). context.seconds는 쓰지 않는다.
//
// additive 클립이면 additive에 그 입력을 넘긴다(7.6.4절): 유효하면(IsValidAdditive) root 표본을
// 기준 root에 대한 차이값으로 바꾸고, useNormalizedScale이 꺼져 있으면 scale에 1을 더한다.
// null이거나 유효하지 않으면 additive가 아닌 클립과 같다(UE와 같다).
//
// 인자: binding은 playback으로 만든 것이다(트랙 수 ROCKS_ASSERT). 할당하지 않는다.
ROCKS_ANIMATIONRUNTIME_API Transform3f
ExtractRootMotionFromRange(const ClipBinding& binding, const ClipPlayback& playback,
                           double startSeconds, double endSeconds, const ClipPoseContext& context,
                           const AdditiveClipInput* additive = nullptr) noexcept;

// context.seconds에서 deltaSeconds만큼 재생한 동안의 root 이동이다(Docs/Design/AnimationRuntime
// 6.2절, UE UAnimSequence::ExtractRootMotion). 클립 끝(역재생이면 시작)을 넘으면 looping일 때
// 반대쪽 끝에서 이어 조각을 누적하고, 아니면 끝에서 멈춘다. 조각마다 ExtractRootMotionFromRange를
// 같은 additive로 부른다.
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
ROCKS_ANIMATIONRUNTIME_API Transform3f ExtractRootMotion(
    const ClipBinding& binding, const ClipPlayback& playback, const ClipPoseContext& context,
    double deltaSeconds, bool looping, const AdditiveClipInput* additive = nullptr) noexcept;

// 위와 같되 지나간 구간을 시작과 끝 시간으로 받는다. context.seconds는 쓰지 않는다. 비용은
// travel.loops에 비례하므로 부르는 쪽이 상한을 둔다. 할당하지 않는다.
ROCKS_ANIMATIONRUNTIME_API Transform3f ExtractRootMotion(
    const ClipBinding& binding, const ClipPlayback& playback, const ClipPoseContext& context,
    const ClipTravel& travel, const AdditiveClipInput* additive = nullptr) noexcept;

} // namespace rocks
