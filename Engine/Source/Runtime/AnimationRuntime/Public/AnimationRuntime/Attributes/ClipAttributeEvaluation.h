#pragma once

#include <AnimationRuntime/AdditiveClipInput.h>
#include <AnimationRuntime/SharedAnimationClip.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>

// 클립에 든 애니메이션 속성의 평가다(Docs/Design/AnimationRuntime 10.2절).
//
// 공통 규칙: binding은 playback으로 만든 것이다(ROCKS_ASSERT). 평가 목록(RequiredBones::Evaluate)에
// 없는 본의 속성은 결과에 없다. 섞는 방식은 EvaluateSharedAnimationClipAttributes만 적는다. 다른
// 함수를 쓰면 이어서 AnimationAttributeBlendModeTable::ApplyTo를 부른다. 할당에 실패하면 그
// 오류이고 out의 내용은 정하지 않는다. 스레드: 입력은 읽기만 한다.
namespace rocks {

class AnimationAttributeBlendModeTable;
class AnimationAttributeSet;
class ClipBinding;
class RequiredBones;
struct ClipPlayback;

// out을 seconds의 값으로 채운다. 첫 키의 앞은 첫 키, 끝 키의 뒤는 끝 키의 값이다. 키 사이에서 수는
// 보간하고 정수와 글은 앞 키의 값이다. 클립의 ClipInterpolation은 따르지 않는다.
//
// 사용 예:
//   if (auto evaluated = EvaluateClipAttributes(binding, playback, required, time, attributes);
//       !evaluated) {
//       return evaluated;
//   }
ROCKS_ANIMATIONRUNTIME_API Result<void> EvaluateClipAttributes(const ClipBinding& binding,
                                                               const ClipPlayback& playback,
                                                               const RequiredBones& required,
                                                               double seconds,
                                                               AnimationAttributeSet& out) noexcept;

// 가산 클립의 차이를 out에 쓴다. 클립에 있는 속성만 나온다. 기준에 같은 속성이 없거나 기준이 기준
// 자세면 값 그대로다. 유효하지 않으면(IsValidAdditive가 거짓) out을 비우고 성공이다. baseScratch는
// 작업 묶음이다.
// 계약: input.type은 None이 아니고 out과 baseScratch는 다른 객체다(ROCKS_ASSERT).
ROCKS_ANIMATIONRUNTIME_API Result<void>
EvaluateAdditiveClipAttributes(const ClipBinding& binding, const ClipPlayback& playback,
                               const RequiredBones& required, double seconds,
                               const AdditiveClipInput& input, AnimationAttributeSet& out,
                               AnimationAttributeSet& baseScratch) noexcept;

// 공용 클립 하나의 속성이다. 가산 클립은 차이를 낸다. modes로 섞는 방식까지 적는다. nullptr이면
// 모두 Blend다. 계약은 EvaluateSharedAnimationClipCurves와 같다.
ROCKS_ANIMATIONRUNTIME_API Result<void> EvaluateSharedAnimationClipAttributes(
    const RequiredBones& required, Span<const SharedAnimationClip> clips,
    Span<const ClipBinding> bindings, uint32 clip, double seconds,
    const AnimationAttributeBlendModeTable* modes, AnimationAttributeSet& out,
    AnimationAttributeSet& baseScratch) noexcept;

} // namespace rocks
