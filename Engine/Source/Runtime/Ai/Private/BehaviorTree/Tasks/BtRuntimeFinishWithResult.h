#pragma once

#include <Ai/BehaviorTree/Runtime/BtRuntimeTask.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyEnum.h>
#include <Core/Text/String.h>

namespace rocks {

// BtTaskFinishWithResult 실행 노드다(UE UBTTask_FinishWithResult — Docs/Design/AiRuntime 8.5절).
// 실행하면 곧바로 result 값으로 끝난다. 값이 BtNodeResult 범위 밖이면 Error 로그 뒤 Failed다.
class BtRuntimeFinishWithResult final : public BtRuntimeTask {
public:
    BtRuntimeFinishWithResult(const ValueOrBlackboardKeyEnum& result, String description) noexcept;

    BtNodeResult ExecuteTask(BehaviorTreeComponent& owner, uint8* memory) const noexcept override;
    Result<void> StaticDescription(String& out) const noexcept override;

private:
    ValueOrBlackboardKeyEnum result_;
    String description_;
};

} // namespace rocks
