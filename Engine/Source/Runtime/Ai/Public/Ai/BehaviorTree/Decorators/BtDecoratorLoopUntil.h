#pragma once

#include <Ai/BehaviorTree/BtDecorator.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyEnum.h>

namespace rocks {

// 가지 결과가 requiredResult가 될 때까지 다시 실행하는 decorator다(UE UBTDecorator_LoopUntil —
// Docs/Design/AiRuntime 8.4절). 중단 모드는 허용하지 않는다.
ROCKS_CLASS()
class ROCKS_AI_API BtDecoratorLoopUntil final : public BtDecorator {
    ROCKS_GENERATED_BODY()

public:
    explicit BtDecoratorLoopUntil(Allocator& allocator) noexcept;

    Result<UniquePtr<BtRuntimeNode>>
    CreateRuntimeNode(BtBuildContext& context) const noexcept override;

    // 멈추는 결과다(UE RequiredResult — BtNodeResult, 기본 Succeeded. Aborted·InProgress는 만들기
    // Warning).
    ROCKS_PROPERTY(Edit, Category = "Decorator") ValueOrBlackboardKeyEnum requiredResult;
};

} // namespace rocks
