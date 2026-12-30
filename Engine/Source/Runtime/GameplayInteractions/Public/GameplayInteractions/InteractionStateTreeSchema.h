#pragma once

#include <Meta/Annotations.h>
#include <Object/ClassRef.h>
#include <StateTree/StateTreeSchema.h>
#include <World/Actor.h>

namespace rocks {

// Smart Object의 자리에서 도는 tree의 스키마다(UE UGameplayInteractionStateTreeSchema —
// Docs/Design/SmartObject 6.1절). StateTreeInteractionBehavior는 이 스키마의 tree만 받는다. 표준
// 노드와 AI 노드, 상호작용 노드를 쓸 수 있다.
//
// 사용 예: 벤치에 앉는 tree. 노드가 문맥 `SmartObjectActor`를 벤치 Actor로 받게
// smartObjectActorClass = BenchActor로 둔다. 벤치가 아닌 객체에서는 시작하지 않는다.
ROCKS_CLASS()
class ROCKS_GAMEPLAYINTERACTIONS_API InteractionStateTreeSchema : public StateTreeSchema {
    ROCKS_GENERATED_BODY()

public:
    // 문맥 data의 이름이다. AiController 말고는 UE와 같다.
    //
    // 자리를 쓰는 Actor다.
    static constexpr StringView ActorName = "Actor";
    // 자리가 있는 객체의 주인 Actor다.
    static constexpr StringView SmartObjectActorName = "SmartObjectActor";
    // 쥐고 있는 예약(SmartObjectClaimHandle)이다.
    static constexpr StringView ClaimedHandleName = "SmartObjectClaimedHandle";
    // 들어온 입구(SmartObjectEntranceHandle)다. 입구로 오지 않았으면 빈 값이다.
    static constexpr StringView EntranceHandleName = "SlotEntranceHandle";
    // 멈춘 까닭(InteractionAbortContext)이다.
    static constexpr StringView AbortContextName = "AbortContext";
    // `Actor`를 조종하는 AI Controller다. 없을 수 있다.
    static constexpr StringView AiControllerName = "AiController";

    static constexpr usize ContextDataCount = 6;

    explicit InteractionStateTreeSchema(Allocator& allocator) noexcept
        : StateTreeSchema(allocator) {
    }

    bool IsNodeTypeAllowed(const TypeLease& nodeType) const noexcept override;

    // `Actor`와 그 Component다. World Subsystem은 노드가 World에서 바로 얻는다.
    bool IsExternalItemAllowed(const TypeLease& type) const noexcept override;

    Span<const StateTreeExternalDataDesc> ContextDataDescs() const noexcept override;

    // 문맥 data `Actor`의 클래스다. 비면 Actor다.
    ROCKS_PROPERTY(Edit, Category = "Defaults") ClassRef<Actor> contextActorClass;
    // 문맥 data `SmartObjectActor`의 클래스다. 비면 Actor다.
    ROCKS_PROPERTY(Edit, Category = "Defaults") ClassRef<Actor> smartObjectActorClass;

private:
    // ContextDataDescs가 필드에서 만들어 빌려주는 값이다.
    ROCKS_NATIVE() mutable StateTreeExternalDataDesc descs_[ContextDataCount];
};

} // namespace rocks
