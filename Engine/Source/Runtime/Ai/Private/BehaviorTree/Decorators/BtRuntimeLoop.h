#pragma once

#include <Ai/BehaviorTree/Runtime/BtNodeMemory.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeDecorator.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyFloat.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyInt.h>
#include <Core/Text/String.h>

namespace rocks {

// Loop 실행 횟수 범위다(UE NumLoops ClampMin·ClampMax — 남은 횟수는 uint8).
inline constexpr int32 BtLoopMinCount = 1;
inline constexpr int32 BtLoopMaxCount = 255;

// BtDecoratorLoop 실행 노드다(UE UBTDecorator_Loop — Docs/Design/AiRuntime 8.4절).
class BtRuntimeLoop final : public BtRuntimeDecorator {
public:
    BtRuntimeLoop(const ValueOrBlackboardKeyInt& numLoops, bool infiniteLoop,
                  const ValueOrBlackboardKeyFloat& infiniteLoopTimeoutTime,
                  String description) noexcept;

    struct Memory {
        double timeStarted = 0.0;
        int32 searchId = 0;
        uint8 remainingExecutions = 0;
    };

    usize InstanceMemorySize() const noexcept override {
        return BtNodeMemory<Memory>::Size;
    }

    usize InstanceMemoryAlignment() const noexcept override {
        return BtNodeMemory<Memory>::Alignment;
    }

    void InitializeMemory(BehaviorTreeComponent& owner, uint8* memory,
                          BtMemoryInit reason) const noexcept override;

    void OnNodeActivation(BtSearchData& search) const noexcept override;

    Result<void> StaticDescription(String& out) const noexcept override;

    // `loops remaining: {n}` 또는 `time remaining: {s}`다(UE DescribeRuntimeValues).
    Result<void> DescribeRuntimeValues(const BehaviorTreeComponent& owner, const uint8* memory,
                                       String& out) const noexcept override;

private:
    // 실행 횟수를 1–255로 자른다(범위 밖은 Warning — 8.6절 7).
    uint8 ClampedLoopCount(BehaviorTreeComponent& owner) const noexcept;

    ValueOrBlackboardKeyInt numLoops_;
    ValueOrBlackboardKeyFloat infiniteLoopTimeoutTime_;
    String description_;
    bool infiniteLoop_;
};

} // namespace rocks
