#pragma once

#include <Ai/BehaviorTree/BtTaskNode.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyFloat.h>

namespace rocks {

// controller Pawn이 소음을 내고 곧바로 Succeeded로 끝나는 task다(UE UBTTask_MakeNoise —
// Docs/Design/AiRuntime 8.20절). Pawn이 instigator인 Actor::MakeNoise다. Pawn이 없으면 Failed,
// 크기가 비유한·음수면 Warning 뒤 Failed다.
ROCKS_CLASS()
class ROCKS_AI_API BtTaskMakeNoise final : public BtTaskNode {
    ROCKS_GENERATED_BODY()

public:
    explicit BtTaskMakeNoise(Allocator& allocator) noexcept;

    Result<UniquePtr<BtRuntimeNode>>
    CreateRuntimeNode(BtBuildContext& context) const noexcept override;

    // 소음 크기다(UE Loudness, 기본 1 — UE 편집 범위 0–1, 값 또는 key라 범위 메타를 달지 않는다).
    ROCKS_PROPERTY(Edit, Category = "Node") ValueOrBlackboardKeyFloat loudness;
};

} // namespace rocks
