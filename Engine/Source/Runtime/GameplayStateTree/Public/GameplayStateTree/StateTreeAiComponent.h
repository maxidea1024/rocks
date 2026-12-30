#pragma once

#include <GameplayStateTree/StateTreeComponent.h>
#include <Meta/Annotations.h>

namespace rocks {

// AI Controller에 붙여 조종하는 Pawn을 움직이는 StateTreeComponent다(UE UStateTreeAIComponent —
// Docs/Design/StateTree 12.6절). 편집기는
// 스키마가 StateTreeAiComponentSchema나 그 파생인 tree를 고르게 한다.
//
// 사용 예: AiController에 붙이고 startAiLogicOnPossess를 켜면 Pawn을 맡을 때 시작한다. 그때는
// SetStartLogicAutomatically(false)로 두어 Pawn 없이 시작하지 않게 한다.
ROCKS_CLASS()
class ROCKS_GAMEPLAYSTATETREE_API StateTreeAiComponent : public StateTreeComponent {
    ROCKS_GENERATED_BODY()

public:
    explicit StateTreeAiComponent(Allocator& allocator) noexcept : StateTreeComponent(allocator) {
    }

    TypeId SchemaType() const noexcept override;
};

} // namespace rocks
