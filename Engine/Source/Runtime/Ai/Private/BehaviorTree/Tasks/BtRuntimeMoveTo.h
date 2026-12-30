#pragma once

#include <Ai/BehaviorTree/Runtime/BtNodeMemory.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeTask.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyBool.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyFloat.h>
#include <Ai/Blackboard/BlackboardComponent.h>
#include <Ai/Blackboard/BlackboardTypes.h>
#include <Core/Math/Vector3.h>
#include <Core/Text/String.h>
#include <GameplayTasks/GameplayTaskTypes.h>
#include <World/Navigation/NavQueryFilter.h>

namespace rocks {

// BtRuntimeMoveTo의 node memory다(UE FBTMoveToTaskMemory — task는 id로 쥔다, AID40).
struct BtMoveToMemory {
    GameplayTaskId task = InvalidGameplayTaskId;
    // 마지막 Vector 목표다(관찰 허용 오차 비교 — 없으면 AiInvalidLocation).
    Vec3d previousGoalLocation{};
    BlackboardObserverHandle observer = 0;
    bool observerCanFinishTask = false;
};

// MoveTo 실행 노드의 값이다(에셋 값 또는 key를 푼 사본).
struct BtMoveToValues {
    ValueOrBlackboardKeyFloat acceptableRadius;
    ValueOrBlackboardKeyFloat observedBlackboardValueTolerance;
    ValueOrBlackboardKeyBool allowStrafe;
    ValueOrBlackboardKeyBool allowPartialPath;
    ValueOrBlackboardKeyBool trackMovingGoal;
    ValueOrBlackboardKeyBool requireNavigableEndLocation;
    ValueOrBlackboardKeyBool projectGoalLocation;
    ValueOrBlackboardKeyBool reachTestIncludesAgentRadius;
    ValueOrBlackboardKeyBool reachTestIncludesGoalRadius;
    ValueOrBlackboardKeyBool startFromPreviousPath;
    BlackboardKey key = InvalidBlackboardKey;
    BlackboardKeyKind keyKind = BlackboardKeyKind::Object;
    bool overrideFilter = false;
    bool observeBlackboardValue = false;
    bool usePathfinding = true;
};

// BtTaskMoveTo·BtTaskMoveDirectlyToward 실행 노드다(UE UBTTask_MoveTo — Docs/Design/AiRuntime
// 8.12절). AiTaskMoveTo를 behavior tree owner로 만들어 돌리고 task가 끝나면 성공·실패로 끝난다.
class BtRuntimeMoveTo final : public BtRuntimeTask {
public:
    BtRuntimeMoveTo(const BtMoveToValues& values, NavQueryFilter filter, String keyName,
                    String description) noexcept;

    usize InstanceMemorySize() const noexcept override {
        return BtNodeMemory<BtMoveToMemory>::Size;
    }

    usize InstanceMemoryAlignment() const noexcept override {
        return BtNodeMemory<BtMoveToMemory>::Alignment;
    }

    void InitializeMemory(BehaviorTreeComponent& owner, uint8* memory,
                          BtMemoryInit reason) const noexcept override;
    BtNodeResult ExecuteTask(BehaviorTreeComponent& owner, uint8* memory) const noexcept override;
    BtNodeResult AbortTask(BehaviorTreeComponent& owner, uint8* memory) const noexcept override;
    void OnTaskFinished(BehaviorTreeComponent& owner, uint8* memory,
                        BtNodeResult result) const noexcept override;
    void OnGameplayTaskDeactivated(BehaviorTreeComponent& owner, uint8* memory,
                                   GameplayTask& task) const noexcept override;
    Result<void> StaticDescription(String& out) const noexcept override;
    Result<void> DescribeRuntimeValues(const BehaviorTreeComponent& owner, const uint8* memory,
                                       String& out) const noexcept override;

private:
    // UE PerformMoveTask: 요청을 만들고 task를 만들거나 다시 써서 움직인다.
    BtNodeResult PerformMoveTask(BehaviorTreeComponent& owner, uint8* memory) const noexcept;
    // UE OnBlackboardValueChange.
    BlackboardNotificationResult HandleBlackboardChange(const BlackboardComponent& blackboard,
                                                        BlackboardKey changed) const noexcept;
    void StopObserving(BehaviorTreeComponent& owner, BtMoveToMemory& state) const noexcept;

    BtMoveToValues values_;
    NavQueryFilter filter_;
    String keyName_;
    String description_;
};

} // namespace rocks
