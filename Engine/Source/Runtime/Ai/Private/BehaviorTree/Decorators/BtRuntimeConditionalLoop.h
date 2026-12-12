#pragma once

#include "BtRuntimeBlackboardCondition.h"

#include <Ai/BehaviorTree/Runtime/BtNodeMemory.h>

namespace rocks {

// BtDecoratorConditionalLoop 실행 노드다(UE UBTDecorator_ConditionalLoop — Docs/Design/AiRuntime
// 8.4절). 진입 조건은 늘 참이고, 가지가 끝날 때 blackboard 조건이 반전과 다르면 부모가 이 가지를
// 다시 고른다(같은 탐색에서 한 번).
class BtRuntimeConditionalLoop final : public BtRuntimeBlackboardCondition {
public:
    BtRuntimeConditionalLoop(BlackboardKey key, const BtBlackboardConditionSettings& settings,
                             String text, String description) noexcept;

    struct Memory {
        int32 searchId = 0;
    };

    usize InstanceMemorySize() const noexcept override {
        return BtNodeMemory<Memory>::Size;
    }

    usize InstanceMemoryAlignment() const noexcept override {
        return BtNodeMemory<Memory>::Alignment;
    }

    void InitializeMemory(BehaviorTreeComponent& owner, uint8* memory,
                          BtMemoryInit reason) const noexcept override;

    bool CalculateRawConditionValue(BehaviorTreeComponent& owner,
                                    uint8* memory) const noexcept override;

    // 관찰을 그만둔다(UE).
    BlackboardNotificationResult
    OnBlackboardKeyValueChange(BehaviorTreeComponent& owner,
                               BlackboardKey changed) const noexcept override;

    void OnNodeDeactivation(BtSearchData& search, BtNodeResult result) const noexcept override;
};

} // namespace rocks
