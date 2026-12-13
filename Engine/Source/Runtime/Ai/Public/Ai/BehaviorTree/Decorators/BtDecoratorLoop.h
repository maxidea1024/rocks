#pragma once

#include <Ai/BehaviorTree/BtDecorator.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyFloat.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyInt.h>

namespace rocks {

// 가지를 numLoops번(또는 무한히) 다시 실행하는 decorator다(UE UBTDecorator_Loop — Docs/Design/
// AiRuntime 8.4절). 중단 모드는 허용하지 않는다.
ROCKS_CLASS()
class ROCKS_AI_API BtDecoratorLoop final : public BtDecorator {
    ROCKS_GENERATED_BODY()

public:
    explicit BtDecoratorLoop(Allocator& allocator) noexcept;

    Result<UniquePtr<BtRuntimeNode>>
    CreateRuntimeNode(BtBuildContext& context) const noexcept override;

    // 실행 횟수다(UE NumLoops, 기본 3, 1–255 — 범위 밖은 Warning 뒤 자른다).
    ROCKS_PROPERTY(Edit, Category = "Decorator") ValueOrBlackboardKeyInt numLoops;

    // 무한 반복이다(UE bInfiniteLoop).
    ROCKS_PROPERTY(Edit, Category = "Decorator") bool infiniteLoop = false;

    // 무한 반복 시간 상한(초)이다(UE InfiniteLoopTimeoutTime, 기본 -1 — 음수면 상한 없음).
    ROCKS_PROPERTY(Edit, Category = "Decorator") ValueOrBlackboardKeyFloat infiniteLoopTimeoutTime;
};

} // namespace rocks
