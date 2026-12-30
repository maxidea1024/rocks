#pragma once

#include <Ai/BehaviorTree/Runtime/BtNodeMemory.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeDecorator.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyBool.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyFloat.h>
#include <Core/Text/String.h>
#include <Tags/Tag.h>

namespace rocks {

// BtDecoratorTagCooldown 실행 노드다(UE UBTDecorator_TagCooldown — Docs/Design/AiRuntime 8.19절).
// 조건은 behavior tree component의 태그 cooldown 끝 시각이 0이거나 지났는지다.
class BtRuntimeTagCooldown final : public BtRuntimeDecorator {
public:
    // tick은 에셋 중단 모드가 None이 아닌지다(UE PostLoad의 bNotifyTick).
    BtRuntimeTagCooldown(const tags::Tag& tag, const ValueOrBlackboardKeyFloat& duration,
                         const ValueOrBlackboardKeyBool& addToExisting,
                         const ValueOrBlackboardKeyBool& activatesCooldown, bool tick,
                         String description) noexcept;

    struct Memory {
        bool requestedRestart = false;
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

    void OnNodeDeactivation(BtSearchData& search, BtNodeResult result) const noexcept override;

    void TickNode(BehaviorTreeComponent& owner, uint8* memory,
                  float deltaSeconds) const noexcept override;

    Result<void> StaticDescription(String& out) const noexcept override;

    // `tag: {이름}`과 잠긴 동안 `{unlock|restart} in {s}s`다(UE DescribeRuntimeValues).
    Result<void> DescribeRuntimeValues(const BehaviorTreeComponent& owner, const uint8* memory,
                                       String& out) const noexcept override;

private:
    bool HasCooldownFinished(const BehaviorTreeComponent& owner) const noexcept;

    tags::Tag tag_;
    ValueOrBlackboardKeyFloat duration_;
    ValueOrBlackboardKeyBool addToExisting_;
    ValueOrBlackboardKeyBool activatesCooldown_;
    String description_;
};

} // namespace rocks
