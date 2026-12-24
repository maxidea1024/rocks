#pragma once

#include <Animation/Composition/AnimationCompositionHandle.h>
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
//
// 스크립트에는 composition과 section이 보이지 않는다(Sparks에 대응하는 타입이 없다). 섹션 이름은
// 스크립트용 이벤트가 문자열로 함께 넘긴다(6.11절).
ROCKS_STRUCT(ScriptType)
struct AnimationCompositionChange {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(ScriptReadOnly)
    AnimationCompositionChangeKind kind = AnimationCompositionChangeKind::Started;
    ROCKS_PROPERTY() AssetId composition;
    // SectionChanged면 들어간 섹션이다. 나머지는 비어 있다.
    ROCKS_PROPERTY() Name section;
    // BlendingOut과 Ended에서 끊겼는지다. 스스로 끝났으면 거짓이다.
    ROCKS_PROPERTY(ScriptReadOnly) bool interrupted = false;
    // NotStarted의 이유다. 나머지는 None이다.
    ROCKS_PROPERTY(ScriptReadOnly)
    AnimationCompositionNotStartedReason reason = AnimationCompositionNotStartedReason::None;
    // 통지의 재생이다.
    ROCKS_PROPERTY(ScriptReadOnly) AnimationCompositionHandle handle;
};

} // namespace rocks
