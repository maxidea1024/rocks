#pragma once

#include <Ai/BehaviorTree/Runtime/BtNodeMemory.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeDecorator.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyEnum.h>

namespace rocks {

// BtDecoratorLoopUntil 실행 노드다(UE UBTDecorator_LoopUntil — Docs/Design/AiRuntime 8.4절).
class BtRuntimeLoopUntil final : public BtRuntimeDecorator {
public:
    explicit BtRuntimeLoopUntil(const ValueOrBlackboardKeyEnum& requiredResult) noexcept;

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

    void OnNodeDeactivation(BtSearchData& search, BtNodeResult result) const noexcept override;

private:
    ValueOrBlackboardKeyEnum requiredResult_;
};

} // namespace rocks
