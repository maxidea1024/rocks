#pragma once

#include <Ai/BehaviorTree/BehaviorTreeComponent.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeTask.h>
#include <Ai/Blackboard/BlackboardTypes.h>
#include <AiTestFixtures/TestMemoryShape.h>
#include <AiTestFixtures/TestNodeHooks.h>

namespace rocks::ai_fixture {

// TestTask의 실행 노드다(memory 크기·정렬과 푼 key를 가진다). 호출을 TestEventLog에 남기고
// TestControl 값대로 끝낸다(Docs/Design/AiRuntime 4.13절). memory가 4 byte 이상이면 앞 칸에
// ExecuteTask 호출 수를 센다.
class TestTaskRuntime final : public BtRuntimeTask {
public:
    TestTaskRuntime(TestMemoryShape memory, TestNodeHooks hooks, bool useTickIntervals,
                    BlackboardKey key) noexcept
        : memory_(memory), hooks_(hooks), key_(key) {
        tickIntervals_ = useTickIntervals;
        notifyTick_ = hooks_.Has(TestNotifyTick);
        notifyTaskFinished_ = hooks_.Has(TestNotifyTaskFinished);
        if (memory_.live != nullptr) {
            ++*memory_.live;
        }
    }

    ~TestTaskRuntime() noexcept override {
        if (memory_.live != nullptr) {
            --*memory_.live;
        }
    }

    usize InstanceMemorySize() const noexcept override {
        return memory_.size;
    }

    usize InstanceMemoryAlignment() const noexcept override {
        return memory_.alignment;
    }

    void InitializeMemory(BehaviorTreeComponent& owner, uint8* memory,
                          BtMemoryInit reason) const noexcept override {
        (void)owner;
        if (reason == BtMemoryInit::Initialize && memory_.HasCounter()) {
            WriteTestCounter(memory, 0);
        }

        hooks_.Record(NodeName(), TestEventKind::InitializeMemory, static_cast<int32>(reason));
    }

    void CleanupMemory(BehaviorTreeComponent& owner, uint8* memory,
                       BtMemoryClear reason) const noexcept override {
        (void)owner;
        (void)memory;
        hooks_.Record(NodeName(), TestEventKind::CleanupMemory, static_cast<int32>(reason));
    }

    BtNodeResult ExecuteTask(BehaviorTreeComponent& owner, uint8* memory) const noexcept override {
        hooks_.Record(NodeName(), TestEventKind::Execute);
        if (memory_.HasCounter()) {
            WriteTestCounter(memory, ReadTestCounter(memory) + 1);
        }

        const TestNodeControl* control = hooks_.Find(NodeName());
        if (control == nullptr) {
            return BtNodeResult::Succeeded;
        }

        if (control->stopOnExecute) {
            owner.StopTree(BtStopMode::Safe);
        }

        if (control->pauseOnExecute) {
            owner.PauseLogic("test");
        }

        if (control->onExecute != nullptr) {
            control->onExecute(*this, owner, control->executeContext);
        }

        if (control->requestOnExecute) {
            owner.RequestExecution(control->requestResult);
        }

        if (control->waitForMessage) {
            if (!WaitForMessage(owner, control->waitMessage, control->waitRequestId)) {
                return BtNodeResult::Failed;
            }

            return BtNodeResult::InProgress;
        }

        return control->result;
    }

    BtNodeResult AbortTask(BehaviorTreeComponent& owner, uint8* memory) const noexcept override {
        (void)memory;
        hooks_.Record(NodeName(), TestEventKind::Abort);
        const TestNodeControl* control = hooks_.Find(NodeName());
        if (control == nullptr) {
            return BtNodeResult::Aborted;
        }

        // latent 중단도 메시지로 끝낼 수 있다(기본 OnMessage가 Aborting이면 FinishLatentAbort).
        if (control->waitForMessage && control->abortResult == BtNodeResult::InProgress &&
            !WaitForMessage(owner, control->waitMessage, control->waitRequestId)) {
            return BtNodeResult::Aborted;
        }

        return control->abortResult;
    }

    void TickTask(BehaviorTreeComponent& owner, uint8* memory,
                  float deltaSeconds) const noexcept override {
        hooks_.Record(NodeName(), TestEventKind::TickTask,
                      TestNodeHooks::Milliseconds(deltaSeconds));
        const TestNodeControl* control = hooks_.Find(NodeName());
        if (control == nullptr) {
            return;
        }

        if (control->tickInterval > 0.0f) {
            SetNextTickTime(memory, control->tickInterval);
        }

        const BtTaskStatus status = owner.TaskStatus(*this);
        if (control->finishOnTick && status == BtTaskStatus::Active) {
            FinishLatentTask(owner, control->tickResult);
        } else if (control->finishAbortOnTick && status == BtTaskStatus::Aborting) {
            FinishLatentAbort(owner);
        }
    }

    void OnMessage(BehaviorTreeComponent& owner, uint8* memory, Name message, AiRequestId requestId,
                   bool success) const noexcept override {
        hooks_.Record(NodeName(), TestEventKind::Message, success ? 1 : 0);
        BtRuntimeTask::OnMessage(owner, memory, message, requestId, success);
    }

    void OnTaskFinished(BehaviorTreeComponent& owner, uint8* memory,
                        BtNodeResult result) const noexcept override {
        (void)owner;
        (void)memory;
        hooks_.Record(NodeName(), TestEventKind::TaskFinished, static_cast<int32>(result));
    }

    BlackboardKey Key() const noexcept {
        return key_;
    }

private:
    TestMemoryShape memory_;
    TestNodeHooks hooks_;
    BlackboardKey key_;
};

} // namespace rocks::ai_fixture
