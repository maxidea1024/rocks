#pragma once

#include <Ai/BehaviorTree/BtTaskNode.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyEnum.h>

namespace rocks {

// 바로 result로 끝나는 task다(UE UBTTask_FinishWithResult — Docs/Design/AiRuntime 8.5절).
ROCKS_CLASS()
class ROCKS_AI_API BtTaskFinishWithResult final : public BtTaskNode {
    ROCKS_GENERATED_BODY()

public:
    explicit BtTaskFinishWithResult(Allocator& allocator) noexcept;

    Result<UniquePtr<BtRuntimeNode>>
    CreateRuntimeNode(BtBuildContext& context) const noexcept override;

    // 끝 결과다(UE Result — BtNodeResult, 기본 Succeeded).
    ROCKS_PROPERTY(Edit, Category = "Result") ValueOrBlackboardKeyEnum result;
};

} // namespace rocks
