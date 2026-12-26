#pragma once

#include <Meta/Annotations.h>
#include <StateTree/StateTreeCondition.h>

namespace rocks {

// 상호작용 tree에서만 쓰는 condition의 기반이다(UE FGameplayInteractionStateTreeCondition —
// Docs/Design/SmartObject 6.5절). 스키마가 InteractionStateTreeSchema가 아닌 tree에 놓으면 컴파일
// Error다.
//
// 사용 예:
//   ROCKS_CLASS()
//   class IsPartnerReady final : public InteractionCondition { ... };
ROCKS_CLASS(Abstract)
class ROCKS_GAMEPLAYINTERACTIONS_API InteractionCondition : public StateTreeCondition {
    ROCKS_GENERATED_BODY()

public:
    explicit InteractionCondition(Allocator& allocator) noexcept : StateTreeCondition(allocator) {
    }

    TypeId RequiredSchema() const noexcept final;
};

} // namespace rocks
