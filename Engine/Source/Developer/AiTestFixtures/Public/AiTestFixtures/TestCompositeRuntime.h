#pragma once

#include <Ai/BehaviorTree/Runtime/BtRuntimeComposite.h>
#include <AiTestFixtures/TestMemoryShape.h>
#include <AiTestFixtures/TestNodeHooks.h>

namespace rocks::ai_fixture {

// TestComposite의 실행 노드다(memory 크기·정렬과 중단 가능 여부를 가진다). 자식 고르기는
// sequence와 같고(앞 자식이 성공하면 다음), memory 초기화·정리를 TestEventLog에 남긴다
// (Docs/Design/AiRuntime 4.13절).
class TestCompositeRuntime final : public BtRuntimeComposite {
public:
    TestCompositeRuntime(TestMemoryShape memory, TestNodeHooks hooks, bool abortLowerPriority,
                         bool abortSelf) noexcept
        : memory_(memory), hooks_(hooks), abortLowerPriority_(abortLowerPriority),
          abortSelf_(abortSelf) {
        if (memory_.live != nullptr) {
            ++*memory_.live;
        }
    }

    ~TestCompositeRuntime() noexcept override {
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

    int32 NextChild(BtSearchData& search, int32 previousChild,
                    BtNodeResult lastResult) const noexcept override {
        (void)search;
        if (previousChild == BtChildNotInitialized) {
            return ChildCount() != 0 ? 0 : BtChildReturnToParent;
        }

        if (lastResult == BtNodeResult::Succeeded &&
            static_cast<usize>(previousChild) + 1 < ChildCount()) {
            return previousChild + 1;
        }

        return BtChildReturnToParent;
    }

    bool CanAbortLowerPriority() const noexcept override {
        return abortLowerPriority_;
    }

    bool CanAbortSelf() const noexcept override {
        return abortSelf_;
    }

private:
    TestMemoryShape memory_;
    TestNodeHooks hooks_;
    bool abortLowerPriority_;
    bool abortSelf_;
};

} // namespace rocks::ai_fixture
