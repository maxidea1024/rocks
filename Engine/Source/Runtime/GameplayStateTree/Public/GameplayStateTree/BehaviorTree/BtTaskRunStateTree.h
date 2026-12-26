#pragma once

#include <Ai/BehaviorTree/BtTaskNode.h>
#include <Meta/Annotations.h>
#include <StateTree/StateTreeReference.h>

namespace rocks {

// StateTree 하나를 돌리고 그 결과로 끝나는 behavior tree task다(UE UBTTask_RunStateTree —
// Docs/Design/StateTree 12.9절). tree의 스키마는 StateTreeComponentSchema나 그 파생이고, 문맥
// data는 StateTreeAiComponent가 주는 것과 같다. tree가 성공하면 성공, 실패하거나 멈추면 실패다.
// task를 중단하면 tree를 멈춘다.
ROCKS_CLASS()
class ROCKS_GAMEPLAYSTATETREE_API BtTaskRunStateTree : public BtTaskNode {
    ROCKS_GENERATED_BODY()

public:
    explicit BtTaskRunStateTree(Allocator& allocator) noexcept;

    Result<UniquePtr<BtRuntimeNode>>
    CreateRuntimeNode(BtBuildContext& context) const noexcept override;

    // 돌릴 tree와 매개변수다. 비면 task가 실패한다.
    ROCKS_PROPERTY(Edit, Category = "Task") StateTreeReference stateTree;
    // tree를 Tick하는 간격(초)이다.
    ROCKS_PROPERTY(Edit, Category = "Task", Min = 0.001,
                   Help = "Seconds between updates of the state tree.")
    float interval = 0.01f;
    // 간격마다 더하는 편차(초, ±)다.
    ROCKS_PROPERTY(Edit, Category = "Task", Min = 0,
                   Help = "Random deviation added to each interval.")
    float randomDeviation = 0.0f;
};

} // namespace rocks
