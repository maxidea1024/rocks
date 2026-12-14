#pragma once

#include <Ai/BehaviorTree/Runtime/BtRuntimeTask.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyFloat.h>

namespace rocks {

// BtTaskMakeNoise 실행 노드다(UE UBTTask_MakeNoise — Docs/Design/AiRuntime 8.20절).
class BtRuntimeMakeNoise final : public BtRuntimeTask {
public:
    explicit BtRuntimeMakeNoise(const ValueOrBlackboardKeyFloat& loudness) noexcept;

    BtNodeResult ExecuteTask(BehaviorTreeComponent& owner, uint8* memory) const noexcept override;

private:
    ValueOrBlackboardKeyFloat loudness_;
};

} // namespace rocks
