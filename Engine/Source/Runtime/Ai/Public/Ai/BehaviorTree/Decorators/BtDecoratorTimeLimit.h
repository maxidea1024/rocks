#pragma once

#include <Ai/BehaviorTree/BtDecorator.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyFloat.h>

namespace rocks {

// 가지가 timeLimit보다 오래 실행되면 중단하는 decorator다(UE UBTDecorator_TimeLimit — Docs/Design/
// AiRuntime 8.4절). 중단 모드 기본은 Self이고 None·LowerPriority는 허용하지 않는다.
ROCKS_CLASS()
class ROCKS_AI_API BtDecoratorTimeLimit final : public BtDecorator {
    ROCKS_GENERATED_BODY()

public:
    explicit BtDecoratorTimeLimit(Allocator& allocator) noexcept;

    Result<UniquePtr<BtRuntimeNode>>
    CreateRuntimeNode(BtBuildContext& context) const noexcept override;

    // 시간 상한(초)이다(UE TimeLimit, 기본 5).
    ROCKS_PROPERTY(Edit, Category = "Decorator") ValueOrBlackboardKeyFloat timeLimit;
};

} // namespace rocks
