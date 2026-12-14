#pragma once

#include <Ai/BehaviorTree/Runtime/BtNodeMemory.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeDecorator.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyFloat.h>
#include <Core/Text/String.h>

namespace rocks {

// BtDecoratorTimeLimit 실행 노드다(UE UBTDecorator_TimeLimit — Docs/Design/AiRuntime 8.4절). tick
// 간격을 쓴다: 활성될 때 다음 Tick을 timeLimit 뒤로 정하고, 그 Tick에서 조건을 거짓으로 바꿔
// 다시 평가를 요청한다.
class BtRuntimeTimeLimit final : public BtRuntimeDecorator {
public:
    BtRuntimeTimeLimit(const ValueOrBlackboardKeyFloat& timeLimit, String description) noexcept;

    struct Memory {
        bool elapsed = false;
    };

    usize InstanceMemorySize() const noexcept override {
        return BtNodeMemory<Memory>::Size;
    }

    usize InstanceMemoryAlignment() const noexcept override {
        return BtNodeMemory<Memory>::Alignment;
    }

    void InitializeMemory(BehaviorTreeComponent& owner, uint8* memory,
                          BtMemoryInit reason) const noexcept override;

    void OnBecomeRelevant(BehaviorTreeComponent& owner, uint8* memory) const noexcept override;

    void OnCeaseRelevant(BehaviorTreeComponent& owner, uint8* memory) const noexcept override;

    bool CalculateRawConditionValue(BehaviorTreeComponent& owner,
                                    uint8* memory) const noexcept override;

    // delta가 limit보다 작으면 계약 위반 Error다(UE ensureMsgf — tick 간격이 막아야 한다).
    void TickNode(BehaviorTreeComponent& owner, uint8* memory,
                  float deltaSeconds) const noexcept override;

    Result<void> StaticDescription(String& out) const noexcept override;

    // `Failed in {s}s`다(UE DescribeRuntimeValues).
    Result<void> DescribeRuntimeValues(const BehaviorTreeComponent& owner, const uint8* memory,
                                       String& out) const noexcept override;

private:
    ValueOrBlackboardKeyFloat timeLimit_;
    String description_;
};

} // namespace rocks
