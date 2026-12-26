#pragma once

#include <Ai/BehaviorTree/BehaviorTreeComponent.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeService.h>
#include <Ai/BehaviorTree/Runtime/BtSearchData.h>
#include <AiTestFixtures/TestMemoryShape.h>
#include <AiTestFixtures/TestNodeHooks.h>

namespace rocks::ai_fixture {

// TestService의 실행 노드다(memory 크기·정렬을 가진다 — service는 tick 간격 special memory를 쓴다).
// 호출을 TestEventLog에 남긴다(Docs/Design/AiRuntime 4.13절). TickNode는 기반을 불러 간격을 잇는다.
class TestServiceRuntime final : public BtRuntimeService {
public:
    TestServiceRuntime(TestMemoryShape memory, TestNodeHooks hooks) noexcept
        : memory_(memory), hooks_(hooks) {
        notifyBecomeRelevant_ = hooks_.Has(TestNotifyBecomeRelevant);
        notifyCeaseRelevant_ = hooks_.Has(TestNotifyCeaseRelevant);
        notifyOnSearch_ = !hooks_.Has(TestNotifyNoSearchStart);
        if (memory_.live != nullptr) {
            ++*memory_.live;
        }
    }

    ~TestServiceRuntime() noexcept override {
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

    void OnBecomeRelevant(BehaviorTreeComponent& owner, uint8* memory) const noexcept override {
        (void)owner;
        (void)memory;
        hooks_.Record(NodeName(), TestEventKind::BecomeRelevant);
    }

    void OnCeaseRelevant(BehaviorTreeComponent& owner, uint8* memory) const noexcept override {
        (void)owner;
        (void)memory;
        hooks_.Record(NodeName(), TestEventKind::CeaseRelevant);
    }

    void TickNode(BehaviorTreeComponent& owner, uint8* memory,
                  float deltaSeconds) const noexcept override {
        hooks_.Record(NodeName(), TestEventKind::TickNode,
                      TestNodeHooks::Milliseconds(deltaSeconds));
        BtRuntimeService::TickNode(owner, memory, deltaSeconds);
    }

    void OnSearchStart(BtSearchData& search) const noexcept override {
        hooks_.Record(NodeName(), TestEventKind::SearchStart);
        BehaviorTreeComponent& owner = search.Owner();
        const TestNodeControl* control = hooks_.Find(NodeName());
        if (control != nullptr && control->stopInSearch) {
            owner.StopTree(BtStopMode::Safe);
        }

        if (control != nullptr && control->cleanupInSearch) {
            owner.Cleanup();
        }
    }

private:
    TestMemoryShape memory_;
    TestNodeHooks hooks_;
};

} // namespace rocks::ai_fixture
