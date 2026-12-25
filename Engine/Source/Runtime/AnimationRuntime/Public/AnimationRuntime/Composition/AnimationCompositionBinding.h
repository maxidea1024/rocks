#pragma once

#include <AnimationRuntime/AdditiveClipInput.h>
#include <AnimationRuntime/ClipBinding.h>
#include <AnimationRuntime/Composition/AnimationCompositionBindingWarning.h>
#include <Core/Containers/Array.h>

namespace rocks {

struct AnimationCompositionData;

// 컴포지션의 모든 클립과 메시 하나의 연결이다(Docs/Design/AnimationComposition 4.5절).
// BuildAnimationCompositionBinding으로 만들고 그 뒤 바꾸지 않는다.
//
// 수명: 할당기는 이 값보다 오래 살아야 한다. 스레드: 만든 뒤에는 여러 스레드가 동시에 읽어도 된다.
struct AnimationCompositionBinding {
    explicit AnimationCompositionBinding(Allocator& allocator) noexcept : clips(allocator) {
    }

    // AnimationCompositionData::clips와 같은 순서다.
    Array<ClipBinding> clips;
};

// composition의 클립을 모두 bones와 연결한다. 메시의 스켈레톤이
// AnimationCompositionData::skeleton과 같은지는 부르는 쪽이 먼저 본다.
//
// 사용 예:
//   AnimationCompositionBinding binding(allocator);
//   Array<AnimationCompositionBindingWarning> warnings(allocator);
//   if (auto built = BuildAnimationCompositionBinding(bones, data, binding, warnings); !built) {
//       ...
//   }
//
// 경고: warnings는 시작할 때 비우고 클립 순서로 담는다(종류는 BuildClipBinding과 같다).
// 오류: BuildClipBinding의 오류(스켈레톤 본 수가 다르면 InvalidArgument), 할당 실패다. 실패하면
// out은 그대로다.
ROCKS_ANIMATIONRUNTIME_API Result<void> BuildAnimationCompositionBinding(
    const PoseSkeleton& bones, const AnimationCompositionData& composition,
    AnimationCompositionBinding& out, Array<AnimationCompositionBindingWarning>& warnings) noexcept;

// 가산 클립 clip의 평가 입력이다(EvaluateAdditiveClipPose). 기준 클립이 비어 있으면 연결도 비어
// 있어 IsValidAdditive가 거짓이다. 할당하지 않는다.
//
// 계약(ROCKS_ASSERT): clip은 composition.clips의 번호이고 가산 클립이다. binding은 composition으로
// 만든 것이다. 결과는 두 값을 가리키므로 그보다 오래 쓰지 않는다.
ROCKS_ANIMATIONRUNTIME_API AdditiveClipInput
AnimationCompositionAdditiveInput(const AnimationCompositionData& composition,
                                  const AnimationCompositionBinding& binding, uint32 clip) noexcept;

} // namespace rocks
