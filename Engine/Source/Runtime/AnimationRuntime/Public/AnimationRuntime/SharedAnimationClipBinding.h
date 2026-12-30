#pragma once

#include <AnimationRuntime/AdditiveClipInput.h>
#include <AnimationRuntime/ClipBinding.h>
#include <AnimationRuntime/SharedAnimationClip.h>
#include <AnimationRuntime/SharedAnimationClipWarning.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>

namespace rocks {

// 재생 자료의 클립을 모두 메시의 본과 연결한다. 컴포지션(AnimationCompositionData::clips)과
// 애니메이션 블렌드(AnimationBlendData::clips)가 쓴다. 메시의 스켈레톤이 재생 자료의 skeleton과
// 같은지는 부르는 쪽이 먼저 본다.
//
// 사용 예:
//   Array<ClipBinding> bindings(allocator);
//   Array<SharedAnimationClipWarning> warnings(allocator);
//   if (auto bound = BindSharedAnimationClips(bones, data.clips.View(), bindings, warnings);
//   !bound) {
//       ...
//   }
//
// 인자: out은 clips와 같은 순서다. warnings는 시작할 때 비우고 클립 순서로 담는다(종류는
// BuildClipBinding과 같다).
// 오류: BuildClipBinding의 오류(스켈레톤 본 수가 다르면 InvalidArgument), 할당 실패다. 실패하면
// out은 그대로다.
ROCKS_ANIMATIONRUNTIME_API Result<void>
BindSharedAnimationClips(const PoseSkeleton& bones, Span<const SharedAnimationClip> clips,
                         Array<ClipBinding>& out,
                         Array<SharedAnimationClipWarning>& warnings) noexcept;

// 가산 클립 clip의 평가 입력이다(EvaluateAdditiveClipPose). 기준 클립이 비어 있으면 연결도 비어
// 있어 IsValidAdditive가 거짓이다. 할당하지 않는다.
//
// 계약(ROCKS_ASSERT): clip은 clips의 번호이고 가산 클립이다. bindings는 clips로 만든 것이다. 결과는
// 두 목록을 가리키므로 그보다 오래 쓰지 않는다.
ROCKS_ANIMATIONRUNTIME_API AdditiveClipInput SharedAnimationClipAdditiveInput(
    Span<const SharedAnimationClip> clips, Span<const ClipBinding> bindings, uint32 clip) noexcept;

} // namespace rocks
