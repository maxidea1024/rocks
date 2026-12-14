#pragma once

#include <Ai/BehaviorTree/Runtime/BtRuntimeDecorator.h>

namespace rocks {

// BtDecoratorReachedMoveGoal 실행 노드다(UE UBTDecorator_ReachedMoveGoal — Docs/Design/AiRuntime
// 8.13절).
class BtRuntimeReachedMoveGoal final : public BtRuntimeDecorator {
public:
    bool CalculateRawConditionValue(BehaviorTreeComponent& owner,
                                    uint8* memory) const noexcept override;
};

} // namespace rocks
