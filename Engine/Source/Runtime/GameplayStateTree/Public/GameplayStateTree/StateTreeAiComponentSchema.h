#pragma once

#include <GameplayStateTree/StateTreeComponentSchema.h>
#include <Gameplay/Ai/AiController.h>
#include <Meta/Annotations.h>
#include <Object/ClassRef.h>

namespace rocks {

// StateTreeAiComponent가 돌리는 tree의 스키마다(UE UStateTreeAIComponentSchema — Docs/Design/
// StateTree 12.3절). 문맥 data `AiController`를 더 주고 AI task·AI condition도 받는다. 문맥
// `Actor`는 기본이 Pawn이라, 컴포넌트를 AI Controller에 붙여도 조종하는 Pawn이다.
ROCKS_CLASS()
class ROCKS_GAMEPLAYSTATETREE_API StateTreeAiComponentSchema : public StateTreeComponentSchema {
    ROCKS_GENERATED_BODY()

public:
    static constexpr StringView AiControllerName = "AiController";

    explicit StateTreeAiComponentSchema(Allocator& allocator) noexcept
        : StateTreeComponentSchema(allocator) {
    }

    bool IsNodeTypeAllowed(const TypeLease& nodeType) const noexcept override;

    Span<const StateTreeExternalDataDesc> ContextDataDescs() const noexcept override;

    // 문맥 data `AiController`의 클래스다. 비면 AiController다.
    ROCKS_PROPERTY(Edit, Category = "Defaults") ClassRef<AiController> aiControllerClass;

protected:
    TypeId DefaultContextActorClass() const noexcept override;

private:
    ROCKS_NATIVE() mutable StateTreeExternalDataDesc aiDescs_[2];
};

} // namespace rocks
