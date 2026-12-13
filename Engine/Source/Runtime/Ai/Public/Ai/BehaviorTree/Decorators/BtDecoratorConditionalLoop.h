#pragma once

#include <Ai/BehaviorTree/Decorators/BtDecoratorBlackboard.h>

namespace rocks {

// blackboard 조건이 참인 동안 가지를 다시 실행하는 decorator다(UE UBTDecorator_ConditionalLoop —
// Docs/Design/AiRuntime 8.4절). 가지 진입 조건은 늘 참이고, 가지가 끝날 때(Aborted 밖) 조건이
// 반전과 다르면 부모가 이 가지를 다시 고른다. 중단 모드는 허용하지 않는다.
ROCKS_CLASS()
class ROCKS_AI_API BtDecoratorConditionalLoop final : public BtDecoratorBlackboard {
    ROCKS_GENERATED_BODY()

public:
    explicit BtDecoratorConditionalLoop(Allocator& allocator) noexcept;

    Result<UniquePtr<BtRuntimeNode>>
    CreateRuntimeNode(BtBuildContext& context) const noexcept override;
};

} // namespace rocks
