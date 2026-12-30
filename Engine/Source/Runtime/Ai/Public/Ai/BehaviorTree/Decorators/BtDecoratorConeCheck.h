#pragma once

#include <Ai/BehaviorTree/BtDecorator.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyFloat.h>
#include <Ai/Blackboard/BlackboardKeySelector.h>

namespace rocks {

// observed가 coneOrigin에서 본 cone 안에 있는지가 조건인 decorator다(UE UBTDecorator_ConeCheck —
// Docs/Design/AiRuntime 8.13절). cone 방향은 coneOrigin → coneDirection이고, coneDirection이
// None이면 coneOrigin의 회전 방향이다. 각은 XY 평면에서 잰다. 활성된 동안 Tick마다 다시 재
// 결과가 바뀌면 가지 평가를 요청한다.
ROCKS_CLASS()
class ROCKS_AI_API BtDecoratorConeCheck final : public BtDecorator {
    ROCKS_GENERATED_BODY()

public:
    explicit BtDecoratorConeCheck(Allocator& allocator) noexcept;

    Result<UniquePtr<BtRuntimeNode>>
    CreateRuntimeNode(BtBuildContext& context) const noexcept override;

    // cone 반각(도)이다(UE ConeHalfAngle, 기본 45).
    ROCKS_PROPERTY(Edit, Category = "Decorator") ValueOrBlackboardKeyFloat coneHalfAngle;
    // cone 꼭짓점(Actor 또는 위치)이다(UE ConeOrigin).
    ROCKS_PROPERTY(Edit, Category = "Blackboard") BlackboardKeySelector coneOrigin;
    // cone 방향 끝점이다. None이면 coneOrigin의 회전 방향이다(UE ConeDirection).
    ROCKS_PROPERTY(Edit, Category = "Blackboard") BlackboardKeySelector coneDirection;
    // 보는 대상이다(UE Observed).
    ROCKS_PROPERTY(Edit, Category = "Blackboard") BlackboardKeySelector observed;
};

} // namespace rocks
