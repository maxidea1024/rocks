#pragma once

#include <Ai/BehaviorTree/Runtime/BtNodeMemory.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeDecorator.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyFloat.h>
#include <Ai/Blackboard/BlackboardTypes.h>
#include <Core/Math/Vector3.h>
#include <Core/Text/String.h>

namespace rocks {

// BtDecoratorKeepInCone 실행 노드다(UE UBTDecorator_KeepInCone — Docs/Design/AiRuntime 8.13절).
class BtRuntimeKeepInCone final : public BtRuntimeDecorator {
public:
    BtRuntimeKeepInCone(const ValueOrBlackboardKeyFloat& halfAngle, BlackboardKey origin,
                        BlackboardKey observed, String description) noexcept;

    struct Memory {
        Vec3d initialDirection{};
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
    void TickNode(BehaviorTreeComponent& owner, uint8* memory,
                  float deltaSeconds) const noexcept override;
    Result<void> StaticDescription(String& out) const noexcept override;
    Result<void> DescribeRuntimeValues(const BehaviorTreeComponent& owner, const uint8* memory,
                                       String& out) const noexcept override;

private:
    // origin → observed 방향이다(UE CalculateCurrentDirection — 어느 위치라도 없으면 거짓).
    bool CurrentDirection(const BehaviorTreeComponent& owner, Vec3d& out) const noexcept;

    ValueOrBlackboardKeyFloat halfAngle_;
    BlackboardKey origin_;
    BlackboardKey observed_;
    String description_;
};

} // namespace rocks
