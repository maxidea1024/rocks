#pragma once

#include <AnimationRuntime/Composition/AnimationCompositionHandle.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <Object/AssetId.h>
#include <WorldIntegration/Components/AnimationCompositionChangeKind.h>
#include <WorldIntegration/Components/AnimationCompositionNotStartedReason.h>

namespace rocks {

// SkeletalMeshComponent::animationCompositionChanged가 넘기는 통지 하나다
// (Docs/Design/AnimationComposition 6.7절). 이벤트를 발행·구독하는 파일은
// WorldIntegration/Components/AnimationCompositionChange.generated.h를 include한다.
//
// 사용 예:
//   (void)mesh.animationCompositionChanged.TryAddLambda(
//       [&](WeakObjectRef<SkeletalMeshComponent>, const AnimationCompositionChange& change)
//       noexcept {
//           if (change.handle == attack && change.kind == AnimationCompositionChangeKind::Ended) {
//               FinishAttack(change.interrupted);
//           }
//       });
ROCKS_STRUCT()
struct AnimationCompositionChange {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() AnimationCompositionChangeKind kind = AnimationCompositionChangeKind::Started;
    ROCKS_PROPERTY() AssetId composition;
    // SectionChanged면 들어간 섹션이다. 나머지는 비어 있다.
    ROCKS_PROPERTY() Name section;
    // BlendingOut과 Ended에서 끊겼는지다. 스스로 끝났으면 거짓이다.
    ROCKS_PROPERTY() bool interrupted = false;
    // NotStarted의 이유다. 나머지는 None이다.
    ROCKS_PROPERTY()
    AnimationCompositionNotStartedReason reason = AnimationCompositionNotStartedReason::None;
    // 통지의 재생이다.
    ROCKS_NATIVE() AnimationCompositionHandle handle;
};

} // namespace rocks
