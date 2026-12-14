#pragma once

#include <Ai/BehaviorTree/BtTaskNode.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyBool.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyFloat.h>
#include <Tags/Tag.h>

namespace rocks {

// 태그 cooldown을 늘리거나 정하고 곧바로 Succeeded로 끝나는 task다(UE UBTTask_SetTagCooldown —
// Docs/Design/AiRuntime 8.19절). 시간이 비유한이면 Warning 뒤 Failed다.
ROCKS_CLASS()
class ROCKS_AI_API BtTaskSetTagCooldown final : public BtTaskNode {
    ROCKS_GENERATED_BODY()

public:
    explicit BtTaskSetTagCooldown(Allocator& allocator) noexcept;

    Result<UniquePtr<BtRuntimeNode>>
    CreateRuntimeNode(BtBuildContext& context) const noexcept override;

    // cooldown 태그다(UE CooldownTag).
    ROCKS_PROPERTY(Edit, Category = "Cooldown") tags::Tag cooldownTag;
    // 참이면 지금 끝 시각에 더하고, 거짓이면 지금 + 시간으로 정한다(UE bAddToExistingDuration).
    ROCKS_PROPERTY(Edit, Category = "Cooldown") ValueOrBlackboardKeyBool addToExistingDuration;
    // 더하거나 정할 시간(초)이다(UE CooldownDuration, 기본 5).
    ROCKS_PROPERTY(Edit, Category = "Cooldown") ValueOrBlackboardKeyFloat cooldownDuration;
};

} // namespace rocks
