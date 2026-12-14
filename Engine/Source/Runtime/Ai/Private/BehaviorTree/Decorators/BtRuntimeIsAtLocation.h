#pragma once

#include <Ai/AiDistanceType.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeDecorator.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyBool.h>
#include <Ai/Blackboard/BlackboardTypes.h>
#include <Core/Text/String.h>

namespace rocks {

// BtDecoratorIsAtLocation 실행 노드다(UE UBTDecorator_IsAtLocation — Docs/Design/AiRuntime
// 8.13절).
class BtRuntimeIsAtLocation final : public BtRuntimeDecorator {
public:
    BtRuntimeIsAtLocation(BlackboardKey key, BlackboardKeyKind kind, float radius,
                          AiDistanceType distanceType,
                          const ValueOrBlackboardKeyBool& useNavAgentGoalLocation,
                          const ValueOrBlackboardKeyBool& pathFindingBasedTest,
                          String description) noexcept;

    bool CalculateRawConditionValue(BehaviorTreeComponent& owner,
                                    uint8* memory) const noexcept override;
    Result<void> StaticDescription(String& out) const noexcept override;

private:
    BlackboardKey key_;
    BlackboardKeyKind kind_;
    float radius_;
    AiDistanceType distanceType_;
    ValueOrBlackboardKeyBool useNavAgentGoalLocation_;
    ValueOrBlackboardKeyBool pathFindingBasedTest_;
    String description_;
};

} // namespace rocks
