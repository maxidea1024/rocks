#pragma once

#include <Ai/BehaviorTree/BtDecorator.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyBool.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyFloat.h>
#include <Tags/Tag.h>

namespace rocks {

// 태그 cooldown이 끝나기 전에는 가지를 막는 decorator다(UE UBTDecorator_TagCooldown —
// Docs/Design/AiRuntime 8.19절). 가지가 끝나면(비활성) activatesCooldown일 때 behavior tree
// component의 태그 cooldown을 늘리거나 정한다. 같은 태그를 쓰는 다른 노드·트리와 cooldown을
// 나눈다. 중단 모드가 None이 아니면 cooldown이 끝날 때 다시 평가를 요청한다. Self 중단은 허용하지
// 않는다.
ROCKS_CLASS()
class ROCKS_AI_API BtDecoratorTagCooldown final : public BtDecorator {
    ROCKS_GENERATED_BODY()

public:
    explicit BtDecoratorTagCooldown(Allocator& allocator) noexcept;

    Result<UniquePtr<BtRuntimeNode>>
    CreateRuntimeNode(BtBuildContext& context) const noexcept override;

    // cooldown 태그다(UE CooldownTag).
    ROCKS_PROPERTY(Edit, Category = "Decorator") tags::Tag cooldownTag;
    // 비활성 때 더하거나 정할 시간(초)이다(UE CooldownDuration, 기본 5).
    ROCKS_PROPERTY(Edit, Category = "Decorator") ValueOrBlackboardKeyFloat cooldownDuration;
    // 참이면 지금 끝 시각에 더하고, 거짓이면 지금 + 시간으로 정한다(UE bAddToExistingDuration).
    ROCKS_PROPERTY(Edit, Category = "Decorator") ValueOrBlackboardKeyBool addToExistingDuration;
    // 비활성 때 cooldown을 더하거나 정하는지다(UE bActivatesCooldown, 기본 참).
    ROCKS_PROPERTY(Edit, Category = "Decorator") ValueOrBlackboardKeyBool activatesCooldown;
};

} // namespace rocks
