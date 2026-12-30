#pragma once

#include "../BtFocusMemory.h"

#include <Ai/BehaviorTree/Runtime/BtNodeMemory.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeTask.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyFloat.h>
#include <Ai/Blackboard/BlackboardTypes.h>
#include <Core/Text/String.h>

namespace rocks {

// BtTaskRotateToFaceBlackboardEntry 실행 노드다(UE UBTTask_RotateToFaceBBEntry —
// Docs/Design/AiRuntime 8.13절).
class BtRuntimeRotateToFace final : public BtRuntimeTask {
public:
    BtRuntimeRotateToFace(BlackboardKey key, BlackboardKeyKind kind,
                          const ValueOrBlackboardKeyFloat& precision, String keyName) noexcept;

    usize InstanceMemorySize() const noexcept override {
        return BtNodeMemory<BtFocusMemory>::Size;
    }

    usize InstanceMemoryAlignment() const noexcept override {
        return BtNodeMemory<BtFocusMemory>::Alignment;
    }

    void InitializeMemory(BehaviorTreeComponent& owner, uint8* memory,
                          BtMemoryInit reason) const noexcept override;
    BtNodeResult ExecuteTask(BehaviorTreeComponent& owner, uint8* memory) const noexcept override;
    void TickTask(BehaviorTreeComponent& owner, uint8* memory,
                  float deltaSeconds) const noexcept override;
    BtNodeResult AbortTask(BehaviorTreeComponent& owner, uint8* memory) const noexcept override;
    Result<void> StaticDescription(String& out) const noexcept override;
    Result<void> DescribeRuntimeValues(const BehaviorTreeComponent& owner, const uint8* memory,
                                       String& out) const noexcept override;

private:
    // 자기가 둔 Gameplay focus가 그대로면 지운다(UE CleanUp).
    void CleanUp(BehaviorTreeComponent& owner, uint8* memory) const noexcept;

    BlackboardKey key_;
    BlackboardKeyKind kind_;
    ValueOrBlackboardKeyFloat precision_;
    String keyName_;
};

} // namespace rocks
