#pragma once

#include <AnimationRuntime/SharedAnimationClipBinding.h>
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
//   Array<SharedAnimationClipWarning> warnings(allocator);
//   if (auto built = BuildAnimationCompositionBinding(bones, data, binding, warnings); !built) {
//       ...
//   }
//
// 경고와 오류는 BindSharedAnimationClips와 같다. 실패하면 out은 그대로다.
ROCKS_ANIMATIONRUNTIME_API Result<void> BuildAnimationCompositionBinding(
    const PoseSkeleton& bones, const AnimationCompositionData& composition,
    AnimationCompositionBinding& out, Array<SharedAnimationClipWarning>& warnings) noexcept;

// 가산 클립 clip의 평가 입력이다(SharedAnimationClipAdditiveInput). binding은 composition으로 만든
// 것이다.
ROCKS_ANIMATIONRUNTIME_API AdditiveClipInput
AnimationCompositionAdditiveInput(const AnimationCompositionData& composition,
                                  const AnimationCompositionBinding& binding, uint32 clip) noexcept;

} // namespace rocks
