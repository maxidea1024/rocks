#pragma once

#include <Ai/BehaviorTree/BehaviorTreeTypes.h>
#include <Ai/BehaviorTree/BtBuildContext.h>
#include <Ai/BehaviorTree/Tasks/BtTaskGameplayTaskBase.h>
#include <AiTestFixtures/TestGameplayTaskRuntime.h>
#include <Meta/Annotations.h>

namespace rocks::ai_fixture {

// 시험 gameplay task 노드다(Docs/Design/AiRuntime 8.15절): BtTaskGameplayTaskBase 파생으로
// TestAiTask를 돌린다.
ROCKS_CLASS()
class TestGameplayTask final : public BtTaskGameplayTaskBase {
    ROCKS_GENERATED_BODY()

public:
    explicit TestGameplayTask(Allocator& allocator) noexcept : BtTaskGameplayTaskBase(allocator) {
    }

    Result<UniquePtr<BtRuntimeNode>>
    CreateRuntimeNode(BtBuildContext& context) const noexcept override {
        ValueOrBlackboardKeyBool wait = waitForGameplayTask;
        (void)wait.ResolveKey(context, "waitForGameplayTask");
        return context.MakeNode<TestGameplayTaskRuntime>(wait, finishOnActivate, claimMovement,
                                                         finishResult);
    }

    // 참이면 task가 활성되자마자 끝난다.
    ROCKS_PROPERTY(Edit, Category = "Test") bool finishOnActivate = false;
    // 참이면 task가 Movement 자원을 요구·주장한다(우선순위 대기열).
    ROCKS_PROPERTY(Edit, Category = "Test") bool claimMovement = true;
    // DetermineGameplayTaskResult가 돌려줄 결과다.
    ROCKS_PROPERTY(Edit, Category = "Test") BtNodeResult finishResult = BtNodeResult::Succeeded;
};

} // namespace rocks::ai_fixture
