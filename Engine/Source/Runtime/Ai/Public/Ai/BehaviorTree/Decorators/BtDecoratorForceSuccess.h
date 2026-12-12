#pragma once

#include <Ai/BehaviorTree/BtDecorator.h>

namespace rocks {

// 가지 결과를 Succeeded로 바꾸는 decorator다(UE UBTDecorator_ForceSuccess — Docs/Design/AiRuntime
// 8.4절). 중단 모드는 허용하지 않는다.
ROCKS_CLASS()
class ROCKS_AI_API BtDecoratorForceSuccess final : public BtDecorator {
    ROCKS_GENERATED_BODY()

public:
    explicit BtDecoratorForceSuccess(Allocator& allocator) noexcept;

    Result<UniquePtr<BtRuntimeNode>>
    CreateRuntimeNode(BtBuildContext& context) const noexcept override;
};

} // namespace rocks
