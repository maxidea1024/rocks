#pragma once

#include <Ai/BehaviorTree/BehaviorTreeTypes.h>
#include <Ai/BehaviorTree/BtDecorator.h>
#include <Ai/Blackboard/BlackboardKeySelector.h>

namespace rocks {

// 두 blackboard key 값을 비교하는 decorator다(UE UBTDecorator_CompareBBEntries — Docs/Design/
// AiRuntime 8.4절). 두 key 종류가 다르면 거짓이다. 두 key를 관찰한다.
ROCKS_CLASS()
class ROCKS_AI_API BtDecoratorCompareBlackboardEntries final : public BtDecorator {
    ROCKS_GENERATED_BODY()

public:
    explicit BtDecoratorCompareBlackboardEntries(Allocator& allocator) noexcept;

    Result<UniquePtr<BtRuntimeNode>>
    CreateRuntimeNode(BtBuildContext& context) const noexcept override;

    // 비교 시험이다(UE Operator).
    ROCKS_PROPERTY(Edit, Category = "Blackboard")
    BtBlackboardEntryComparison operation = BtBlackboardEntryComparison::Equal;

    // 비교하는 두 key다(UE BlackboardKeyA·BlackboardKeyB).
    ROCKS_PROPERTY(Edit, Category = "Blackboard") BlackboardKeySelector blackboardKeyA;

    ROCKS_PROPERTY(Edit, Category = "Blackboard") BlackboardKeySelector blackboardKeyB;
};

} // namespace rocks
