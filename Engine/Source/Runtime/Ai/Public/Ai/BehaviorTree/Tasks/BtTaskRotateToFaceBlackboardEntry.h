#pragma once

#include <Ai/BehaviorTree/Tasks/BtTaskBlackboardBase.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyFloat.h>

namespace rocks {

// AI Pawn이 blackboard 대상(Actor·위치·회전)을 바라볼 때까지 도는 task다(UE
// UBTTask_RotateToFaceBBEntry — Docs/Design/AiRuntime 8.13절). AiController focus의 Gameplay
// 칸을 두고, Pawn 앞 방향과 대상 방향의 XY 각이 precision 안이면 성공한다. 끝나면 자기가 둔
// focus만 지운다.
ROCKS_CLASS()
class ROCKS_AI_API BtTaskRotateToFaceBlackboardEntry final : public BtTaskBlackboardBase {
    ROCKS_GENERATED_BODY()

public:
    explicit BtTaskRotateToFaceBlackboardEntry(Allocator& allocator) noexcept;

    Result<UniquePtr<BtRuntimeNode>>
    CreateRuntimeNode(BtBuildContext& context) const noexcept override;

    // 성공으로 보는 각(도)이다(UE Precision, 기본 10).
    ROCKS_PROPERTY(Edit, Category = "Node") ValueOrBlackboardKeyFloat precision;
};

} // namespace rocks
