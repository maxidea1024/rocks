#pragma once

#include <Ai/BehaviorTree/BtDecorator.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyBool.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyFloat.h>
#include <Tags/Tag.h>

namespace rocks {

// 가지가 끝나면(비활성) 태그 cooldown을 늘리거나 정하는 decorator다(UE
// UBTDecorator_SetTagCooldown — Docs/Design/AiRuntime 8.19절). 조건은 늘 참이고 중단 모드는
// None뿐이다. 막는 쪽은 같은 태그의 BtDecoratorTagCooldown이다.
ROCKS_CLASS()
class ROCKS_AI_API BtDecoratorSetTagCooldown final : public BtDecorator {
    ROCKS_GENERATED_BODY()

public:
    explicit BtDecoratorSetTagCooldown(Allocator& allocator) noexcept;

    Result<UniquePtr<BtRuntimeNode>>
    CreateRuntimeNode(BtBuildContext& context) const noexcept override;

    // cooldown 태그다(UE CooldownTag).
    ROCKS_PROPERTY(Edit, Category = "Decorator") tags::Tag cooldownTag;
    // 더하거나 정할 시간(초)이다(UE CooldownDuration, 기본 5).
    ROCKS_PROPERTY(Edit, Category = "Decorator") ValueOrBlackboardKeyFloat cooldownDuration;
    // 참이면 지금 끝 시각에 더하고, 거짓이면 지금 + 시간으로 정한다(UE bAddToExistingDuration).
    ROCKS_PROPERTY(Edit, Category = "Decorator") ValueOrBlackboardKeyBool addToExistingDuration;
};

} // namespace rocks
