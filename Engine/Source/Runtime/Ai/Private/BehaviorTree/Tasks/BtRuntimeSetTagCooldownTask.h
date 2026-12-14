#pragma once

#include <Ai/BehaviorTree/Runtime/BtRuntimeTask.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyBool.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyFloat.h>
#include <Core/Text/String.h>
#include <Tags/Tag.h>

namespace rocks {

// BtTaskSetTagCooldown 실행 노드다(UE UBTTask_SetTagCooldown — Docs/Design/AiRuntime 8.19절).
class BtRuntimeSetTagCooldownTask final : public BtRuntimeTask {
public:
    BtRuntimeSetTagCooldownTask(const tags::Tag& tag, const ValueOrBlackboardKeyFloat& duration,
                                const ValueOrBlackboardKeyBool& addToExisting,
                                String description) noexcept;

    BtNodeResult ExecuteTask(BehaviorTreeComponent& owner, uint8* memory) const noexcept override;
    Result<void> StaticDescription(String& out) const noexcept override;

private:
    tags::Tag tag_;
    ValueOrBlackboardKeyFloat duration_;
    ValueOrBlackboardKeyBool addToExisting_;
    String description_;
};

} // namespace rocks
