#pragma once

#include <Ai/BehaviorTree/BehaviorTreeComponent.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeDecorator.h>
#include <Ai/BehaviorTree/Runtime/BtSearchData.h>
#include <Ai/Blackboard/BlackboardTypes.h>
#include <AiTestFixtures/TestMemoryShape.h>
#include <AiTestFixtures/TestNodeHooks.h>

namespace rocks::ai_fixture {

// TestDecorator의 실행 노드다(memory 크기·정렬과 푼 key를 가진다). 호출을 TestEventLog에 남기고
// 조건은 TestControl 값이다(Docs/Design/AiRuntime 4.13절). memory가 4 byte 이상이면 앞 칸에 조건
// 계산 수를 센다(탐색 되돌림 시험).
class TestDecoratorRuntime final : public BtRuntimeDecorator {
public:
    TestDecoratorRuntime(TestMemoryShape memory, TestNodeHooks hooks, bool useTickIntervals,
                         BlackboardKey key) noexcept
        : memory_(memory), hooks_(hooks), key_(key) {
        tickIntervals_ = useTickIntervals;
        notifyTick_ = hooks_.Has(TestNotifyTick);
        notifyBecomeRelevant_ = hooks_.Has(TestNotifyBecomeRelevant);
        notifyCeaseRelevant_ = hooks_.Has(TestNotifyCeaseRelevant);
        notifyActivation_ = hooks_.Has(TestNotifyActivation);
        notifyDeactivation_ = hooks_.Has(TestNotifyDeactivation);
        notifyProcessed_ = hooks_.Has(TestNotifyProcessed);
        if (memory_.live != nullptr) {
            ++*memory_.live;
        }
    }

    ~TestDecoratorRuntime() noexcept override {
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

    bool CalculateRawConditionValue(BehaviorTreeComponent& owner,
                                    uint8* memory) const noexcept override {
        if (memory_.HasCounter()) {
            WriteTestCounter(memory, ReadTestCounter(memory) + 1);
        }

        const TestNodeControl* control = hooks_.Find(NodeName());
        const bool value = control != nullptr ? control->condition : true;
        hooks_.Record(NodeName(), TestEventKind::Condition, value ? 1 : 0);
        if (control != nullptr && control->stopInSearch) {
            owner.StopTree(BtStopMode::Safe);
        }

        if (control != nullptr && control->cleanupInSearch) {
            owner.Cleanup();
        }

        return value;
    }

    void OnNodeActivation(BtSearchData& search) const noexcept override {
        (void)search;
        hooks_.Record(NodeName(), TestEventKind::Activation);
    }

    void OnNodeDeactivation(BtSearchData& search, BtNodeResult result) const noexcept override {
        (void)search;
        hooks_.Record(NodeName(), TestEventKind::Deactivation, static_cast<int32>(result));
    }

    void OnNodeProcessed(BtSearchData& search, BtNodeResult& result) const noexcept override {
        (void)search;
        hooks_.Record(NodeName(), TestEventKind::Processed, static_cast<int32>(result));
    }

    void OnBecomeRelevant(BehaviorTreeComponent& owner, uint8* memory) const noexcept override {
        (void)memory;
        hooks_.Record(NodeName(), TestEventKind::BecomeRelevant);
        const TestNodeControl* control = hooks_.Find(NodeName());
        if (control != nullptr && control->flowAbortOnRelevant) {
            ConditionalFlowAbort(owner, control->flowAbortRequest);
        }
    }

    void OnCeaseRelevant(BehaviorTreeComponent& owner, uint8* memory) const noexcept override {
        (void)owner;
        (void)memory;
        hooks_.Record(NodeName(), TestEventKind::CeaseRelevant);
    }

    void TickNode(BehaviorTreeComponent& owner, uint8* memory,
                  float deltaSeconds) const noexcept override {
        (void)memory;
        hooks_.Record(NodeName(), TestEventKind::TickNode,
                      TestNodeHooks::Milliseconds(deltaSeconds));
        const TestNodeControl* control = hooks_.Find(NodeName());
        if (control != nullptr && control->flowAbortOnTick) {
            ConditionalFlowAbort(owner, control->flowAbortRequest);
        }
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
