#pragma once

#include <Ai/BehaviorTree/BtDecorator.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyFloat.h>

namespace rocks {

// 가지가 끝난 뒤 coolDownTime 동안 가지를 막는 decorator다(UE UBTDecorator_Cooldown —
// Docs/Design/AiRuntime 8.4절). 중단 모드가 None이 아니면 시간이 지날 때 다시 평가를 요청한다.
// Self 중단은 허용하지 않는다.
ROCKS_CLASS()
class ROCKS_AI_API BtDecoratorCooldown final : public BtDecorator {
    ROCKS_GENERATED_BODY()

public:
    explicit BtDecoratorCooldown(Allocator& allocator) noexcept;

    Result<UniquePtr<BtRuntimeNode>>
    CreateRuntimeNode(BtBuildContext& context) const noexcept override;

    // 잠그는 시간(초)이다(UE CoolDownTime, 기본 5).
    ROCKS_PROPERTY(Edit, Category = "Decorator") ValueOrBlackboardKeyFloat coolDownTime;
};

} // namespace rocks
