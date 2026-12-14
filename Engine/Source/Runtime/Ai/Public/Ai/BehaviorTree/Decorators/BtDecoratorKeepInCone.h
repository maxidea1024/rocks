#pragma once

#include <Ai/BehaviorTree/BtDecorator.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyFloat.h>
#include <Ai/Blackboard/BlackboardKeySelector.h>

namespace rocks {

// 활성될 때 coneOrigin → observed 방향을 두고, observed가 그 방향의 cone을 벗어나면 가지를
// 떠나는 decorator다(UE UBTDecorator_KeepInCone — Docs/Design/AiRuntime 8.13절). 중단 모드는
// Self다(None·LowerPriority 허용 없음). coneOrigin의 기본 key는 SelfActor다(생성자는 Name pool이
// 없어 None으로 두고 만들 때 SelfActor로 푼다 — 8.17절).
ROCKS_CLASS()
class ROCKS_AI_API BtDecoratorKeepInCone final : public BtDecorator {
    ROCKS_GENERATED_BODY()

public:
    explicit BtDecoratorKeepInCone(Allocator& allocator) noexcept;

    Result<UniquePtr<BtRuntimeNode>>
    CreateRuntimeNode(BtBuildContext& context) const noexcept override;

    // cone 반각(도)이다(UE ConeHalfAngle, 기본 45).
    ROCKS_PROPERTY(Edit, Category = "Decorator") ValueOrBlackboardKeyFloat coneHalfAngle;
    // cone 꼭짓점이다(UE ConeOrigin, 기본 SelfActor).
    ROCKS_PROPERTY(Edit, Category = "Blackboard") BlackboardKeySelector coneOrigin;
    // 보는 대상이다(UE Observed).
    ROCKS_PROPERTY(Edit, Category = "Blackboard") BlackboardKeySelector observed;
};

} // namespace rocks
