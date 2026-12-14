#pragma once

#include <Ai/AiDistanceType.h>
#include <Ai/DataProviders/AiDataProviderFloatValue.h>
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

    // provider 반경을 쓴다(UE bUseParametrizedRadius — 11.12절). 오류: binding 복사 할당 실패.
    Result<void> SetParametrizedRadius(bool use, const AiDataProviderFloatValue& radius,
                                       Allocator& allocator) noexcept {
        useParametrizedRadius_ = use;
        return parametrizedRadius_.TryCopyFrom(radius, allocator);
    }

private:
    bool useParametrizedRadius_ = false;
    AiDataProviderFloatValue parametrizedRadius_;
    BlackboardKey key_;
    BlackboardKeyKind kind_;
    float radius_;
    AiDistanceType distanceType_;
    ValueOrBlackboardKeyBool useNavAgentGoalLocation_;
    ValueOrBlackboardKeyBool pathFindingBasedTest_;
    String description_;
};

} // namespace rocks
