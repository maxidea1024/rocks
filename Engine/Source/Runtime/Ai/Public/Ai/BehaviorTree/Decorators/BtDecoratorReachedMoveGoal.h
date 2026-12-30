#pragma once

#include <Ai/BehaviorTree/BtDecorator.h>

namespace rocks {

// 마지막 이동이 목표에 닿아 끝났는지가 조건인 decorator다(UE UBTDecorator_ReachedMoveGoal —
// Docs/Design/AiRuntime 8.13절, 경로 추종 DidMoveReachGoal). 중단 모드는 None이다.
ROCKS_CLASS()
class ROCKS_AI_API BtDecoratorReachedMoveGoal final : public BtDecorator {
    ROCKS_GENERATED_BODY()

public:
    explicit BtDecoratorReachedMoveGoal(Allocator& allocator) noexcept;

    Result<UniquePtr<BtRuntimeNode>>
    CreateRuntimeNode(BtBuildContext& context) const noexcept override;
};

} // namespace rocks
