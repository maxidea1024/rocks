#pragma once

#include <GameplayStateTree/StateTreeScheduledTickPolicy.h>
#include <Meta/Annotations.h>
#include <Object/ClassRef.h>
#include <StateTree/StateTreeSchema.h>
#include <World/Actor.h>

namespace rocks {

// Actor에 붙은 StateTreeComponent가 돌리는 tree의 스키마다(UE UStateTreeComponentSchema —
// Docs/Design/StateTree 12.3절). 문맥 data `Actor`를 주고, 표준 노드와 World를 쓰는 노드를 받는다.
// AI task·AI condition은 받지 않는다(StateTreeAiComponentSchema가 받는다).
//
// 사용 예: 문이 열린 정도를 다루는 tree의 스키마에 contextActorClass = DoorActor를 두면, 노드가
// 문맥 `Actor`를 DoorActor로 받는다. 주인이 DoorActor가 아니면 시작하지 않는다.
ROCKS_CLASS()
class ROCKS_GAMEPLAYSTATETREE_API StateTreeComponentSchema : public StateTreeSchema {
    ROCKS_GENERATED_BODY()

public:
    // 문맥 data의 이름이다(StateTreeExecutionContext::SetContextDataByName).
    static constexpr StringView ActorName = "Actor";

    explicit StateTreeComponentSchema(Allocator& allocator) noexcept : StateTreeSchema(allocator) {
    }

    bool IsNodeTypeAllowed(const TypeLease& nodeType) const noexcept override;

    // Actor와 Component의 파생 클래스다. World Subsystem은 노드가 World에서 바로 얻는다(SRD113).
    bool IsExternalItemAllowed(const TypeLease& type) const noexcept override;

    bool IsScheduledTickAllowed() const noexcept override;

    Span<const StateTreeExternalDataDesc> ContextDataDescs() const noexcept override;

    // 문맥 data `Actor`의 클래스다. 비면 이 스키마의 기본(여기서는 Actor)이다.
    ROCKS_PROPERTY(Edit, Category = "Defaults") ClassRef<Actor> contextActorClass;

    ROCKS_PROPERTY(Edit, Category = "Defaults")
    StateTreeScheduledTickPolicy scheduledTickPolicy = StateTreeScheduledTickPolicy::Default;

protected:
    // 표준 노드 다섯 종류의 파생인지다.
    static bool IsStandardNodeType(const TypeLease& nodeType) noexcept;

    // contextActorClass가 비었을 때의 클래스다.
    virtual TypeId DefaultContextActorClass() const noexcept;

    // 문맥 data `Actor`의 서술이다.
    StateTreeExternalDataDesc ActorDesc() const noexcept;

private:
    // ContextDataDescs가 필드에서 만들어 빌려주는 값이다.
    ROCKS_NATIVE() mutable StateTreeExternalDataDesc desc_;
};

} // namespace rocks
