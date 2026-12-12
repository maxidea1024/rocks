#pragma once

#include <Ai/BehaviorTree/Runtime/BtNodeMemory.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeDecorator.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyFloat.h>
#include <Core/Text/String.h>

namespace rocks {

// BtDecoratorCooldown 실행 노드다(UE UBTDecorator_Cooldown — Docs/Design/AiRuntime 8.4절).
class BtRuntimeCooldown final : public BtRuntimeDecorator {
public:
    // tick은 에셋 중단 모드가 None이 아닌지다(UE PostLoad의 bNotifyTick).
    BtRuntimeCooldown(const ValueOrBlackboardKeyFloat& coolDownTime, bool tick,
                      String description) noexcept;

    struct Memory {
        double lastUseTimestamp = 0.0;
        bool requestedRestart = false;
    };

    usize InstanceMemorySize() const noexcept override {
        return BtNodeMemory<Memory>::Size;
    }

    usize InstanceMemoryAlignment() const noexcept override {
        return BtNodeMemory<Memory>::Alignment;
    }

    // Initialize면 마지막 사용 시각을 double 최솟값으로 정하고, 늘 재시작 요청 표지를 지운다(UE).
    void InitializeMemory(BehaviorTreeComponent& owner, uint8* memory,
                          BtMemoryInit reason) const noexcept override;

    bool CalculateRawConditionValue(BehaviorTreeComponent& owner,
                                    uint8* memory) const noexcept override;

    void OnNodeDeactivation(BtSearchData& search, BtNodeResult result) const noexcept override;

    void TickNode(BehaviorTreeComponent& owner, uint8* memory,
                  float deltaSeconds) const noexcept override;

    Result<void> StaticDescription(String& out) const noexcept override;

    // `unlock·restart in {s}s`다(잠긴 동안 — UE DescribeRuntimeValues).
    Result<void> DescribeRuntimeValues(const BehaviorTreeComponent& owner, const uint8* memory,
                                       String& out) const noexcept override;

private:
    ValueOrBlackboardKeyFloat coolDownTime_;
    String description_;
};

} // namespace rocks
