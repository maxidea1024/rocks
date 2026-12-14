#pragma once

#include <Ai/BehaviorTree/BehaviorTreeComponent.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeGameplayTaskBase.h>
#include <AiTestFixtures/TestAiTask.h>

namespace rocks::ai_fixture {

// TestGameplayTask의 실행 노드다(Docs/Design/AiRuntime 8.15절): TestAiTask를 behavior tree
// owner로 만들어 StartGameplayTask로 시작한다. 끝 결과는 finishResult다.
class TestGameplayTaskRuntime final : public BtRuntimeGameplayTaskBase {
public:
    TestGameplayTaskRuntime(const ValueOrBlackboardKeyBool& wait, bool finishOnActivate,
                            bool claimMovement, BtNodeResult finishResult) noexcept
        : BtRuntimeGameplayTaskBase(wait), finishOnActivate_(finishOnActivate),
          claimMovement_(claimMovement), finishResult_(finishResult) {
    }

    BtNodeResult ExecuteTask(BehaviorTreeComponent& owner, uint8* memory) const noexcept override {
        auto made = NewBtAiTask<TestAiTask>(owner, memory);
        if (!made) {
            return BtNodeResult::Failed;
        }

        made.Value()->Configure(finishOnActivate_, claimMovement_);
        return StartGameplayTask(owner, memory, *made.Value());
    }

protected:
    BtNodeResult DetermineGameplayTaskResult(const AiTask& task) const noexcept override {
        (void)task;
        return finishResult_;
    }

private:
    bool finishOnActivate_;
    bool claimMovement_;
    BtNodeResult finishResult_;
};

} // namespace rocks::ai_fixture
