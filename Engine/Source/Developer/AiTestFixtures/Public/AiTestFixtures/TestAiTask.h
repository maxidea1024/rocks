#pragma once

#include <Ai/Tasks/AiTask.h>
#include <Gameplay/Ai/AiResources.h>

namespace rocks::ai_fixture {

// 시험 AI task다(Docs/Design/AiRuntime 8.15절): 시험이 끝낼 때까지 Active로 남거나, 활성되자마자
// 끝난다. claimMovement면 Movement 자원을 요구·주장해 우선순위 대기열에 든다.
class TestAiTask final : public AiTask {
public:
    explicit TestAiTask(Allocator& allocator) noexcept : AiTask(allocator) {
    }

    // 활성화 전에 정한다.
    void Configure(bool finishOnActivate, bool claimMovement) noexcept {
        finishOnActivate_ = finishOnActivate;
        if (claimMovement) {
            AddRequiredResource(AiResourceMovement);
            AddClaimedResource(AiResourceMovement);
        }
    }

    StringView DebugName() const noexcept override {
        return "TestAiTask";
    }

protected:
    void Activate() noexcept override {
        AiTask::Activate();
        if (finishOnActivate_) {
            EndTask();
        }
    }

private:
    bool finishOnActivate_ = false;
};

} // namespace rocks::ai_fixture
