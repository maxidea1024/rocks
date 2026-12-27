#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 상태 기계의 지금 상태가 바뀐 일 하나다(Docs/Design/AnimationGraph 16.10절).
// SkeletalMeshComponent::animationStateChanged가 넘긴다. 이벤트를 발행·구독하는 파일은
// AnimationGraph/AnimationStateChange.generated.h를 include한다.
//
// 사용 예:
//   (void)mesh.animationStateChanged.TryAddLambda(
//       [&](WeakObjectRef<SkeletalMeshComponent>, const AnimationStateChange& change) noexcept {
//           if (change.machine == locomotion && change.next == landing) {
//               PlayLandingSound();
//           }
//       });
ROCKS_STRUCT()
struct AnimationStateChange {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() Name machine;
    // 처음 들어간 상태이거나, 다시 살아나 입구로 돌아갔거나, 분기점에서 나왔으면 비어 있다.
    ROCKS_PROPERTY() Name previous;
    ROCKS_PROPERTY() Name next;
};

} // namespace rocks
