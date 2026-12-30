#pragma once

#include <Ai/BehaviorTree/Runtime/BtRuntimeBlackboardDecorator.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyClass.h>
#include <Core/Text/String.h>

namespace rocks {

// BtDecoratorIsBlackboardEntryOfClass 실행 노드다(UE UBTDecorator_IsBBEntryOfClass — Docs/Design/
// AiRuntime 8.4절).
class BtRuntimeIsBlackboardEntryOfClass final : public BtRuntimeBlackboardDecorator {
public:
    BtRuntimeIsBlackboardEntryOfClass(BlackboardKey key, const ValueOrBlackboardKeyClass& testClass,
                                      String description) noexcept;

    // key 객체가 살아 있고 그 형식이 testClass와 같거나 파생이다.
    bool CalculateRawConditionValue(BehaviorTreeComponent& owner,
                                    uint8* memory) const noexcept override;

    // 조건이 반전과 다르면 다시 평가를 요청한다(UE).
    BlackboardNotificationResult
    OnBlackboardKeyValueChange(BehaviorTreeComponent& owner,
                               BlackboardKey changed) const noexcept override;

    Result<void> StaticDescription(String& out) const noexcept override;

    // 설정 설명과 같다(UE DescribeRuntimeValues).
    Result<void> DescribeRuntimeValues(const BehaviorTreeComponent& owner, const uint8* memory,
                                       String& out) const noexcept override;

private:
    ValueOrBlackboardKeyClass testClass_;
    String description_;
};

} // namespace rocks
