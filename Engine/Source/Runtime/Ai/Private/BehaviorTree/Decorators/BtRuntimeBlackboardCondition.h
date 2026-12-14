#pragma once

#include <Ai/BehaviorTree/BehaviorTreeTypes.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeBlackboardDecorator.h>
#include <Ai/Blackboard/BlackboardTypes.h>
#include <Core/Text/String.h>

namespace rocks {

// BtDecoratorBlackboard 실행 노드다(UE UBTDecorator_Blackboard — Docs/Design/AiRuntime 8.4절).
// 조건은 key 시험 종류에 맞는 연산이고, key가 바뀌면 notifyObserver대로 ConditionalFlowAbort다.
// BtRuntimeConditionalLoop가 같은 평가를 쓴다.
struct BtBlackboardConditionSettings {
    BasicKeyOperation basicOperation = BasicKeyOperation::Set;
    ArithmeticKeyOperation arithmeticOperation = ArithmeticKeyOperation::Equal;
    TextKeyOperation textOperation = TextKeyOperation::Equal;
    int32 intValue = 0;
    float floatValue = 0.0f;
    BtBlackboardRestart notifyObserver = BtBlackboardRestart::ResultChange;
};

class BtRuntimeBlackboardCondition : public BtRuntimeBlackboardDecorator {
public:
    // text·description은 node allocator 글자다(옮겨 받는다).
    BtRuntimeBlackboardCondition(BlackboardKey key, const BtBlackboardConditionSettings& settings,
                                 String text, String description) noexcept;

    bool CalculateRawConditionValue(BehaviorTreeComponent& owner,
                                    uint8* memory) const noexcept override;

    BlackboardNotificationResult
    OnBlackboardKeyValueChange(BehaviorTreeComponent& owner,
                               BlackboardKey changed) const noexcept override;

    Result<void> StaticDescription(String& out) const noexcept override;

    // `value: {값} (pass·fail)`이다(UE DescribeRuntimeValues).
    Result<void> DescribeRuntimeValues(const BehaviorTreeComponent& owner, const uint8* memory,
                                       String& out) const noexcept override;

protected:
    // blackboard로 조건을 본다(UE EvaluateOnBlackboard — key가 없으면 거짓).
    bool EvaluateOnBlackboard(const BlackboardComponent& blackboard) const noexcept;

    // owner의 blackboard로 조건을 본다(blackboard가 없으면 거짓).
    bool EvaluateOwner(const BehaviorTreeComponent& owner) const noexcept;

private:
    BtBlackboardConditionSettings settings_;
    String text_;
    String description_;
};

} // namespace rocks
