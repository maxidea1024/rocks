#pragma once

#include <Meta/Annotations.h>
#include <SmartObjects/SmartObjectBehaviorDefinition.h>
#include <StateTree/StateTreeReference.h>

namespace rocks {

// 자리에서 StateTree 하나를 돌리는 행동이다(UE UGameplayInteractionSmartObjectBehaviorDefinition —
// Docs/Design/SmartObject 6.1절). 정의를 로드하면 tree도 같이 로드된다. tree의 스키마는
// InteractionStateTreeSchema여야 하고, 아니거나 tree가 없으면 정의를 만들 수 없다. 실행 형식은
// StateTreeInteractionRuntime이다.
//
// 사용 예: 벤치 정의의 자리에 이 행동을 넣고 stateTree에 앉기 tree를 고른다. AI는
// AiTaskUseSmartObject로 그 자리에 가서 tree를 돌린다.
ROCKS_CLASS(ScriptType, DisplayName = "State Tree Interaction")
class ROCKS_GAMEPLAYINTERACTIONS_API StateTreeInteractionBehavior
    : public SmartObjectBehaviorDefinition {
    ROCKS_GENERATED_BODY()

public:
    explicit StateTreeInteractionBehavior(Allocator& allocator) noexcept
        : SmartObjectBehaviorDefinition(allocator), stateTree(allocator) {
    }

    Result<UniquePtr<SmartObjectRuntimeBehavior>>
    CreateRuntimeBehavior(SmartObjectBuildContext& context) const noexcept override;

    // 돌릴 tree와 그 매개변수다.
    ROCKS_PROPERTY(Edit, Category = "SmartObject") StateTreeReference stateTree;
};

} // namespace rocks
