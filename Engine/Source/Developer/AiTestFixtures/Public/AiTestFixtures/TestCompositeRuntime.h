#pragma once

#include <Ai/BehaviorTree/Runtime/BtRuntimeComposite.h>
#include <AiTestFixtures/TestMemoryShape.h>

namespace rocks::ai_fixture {

// TestComposite의 실행 노드다(memory 크기·정렬과 중단 가능 여부를 가진다).
class TestCompositeRuntime final : public BtRuntimeComposite {
public:
    TestCompositeRuntime(TestMemoryShape memory, bool abortLowerPriority, bool abortSelf) noexcept
        : memory_(memory), abortLowerPriority_(abortLowerPriority), abortSelf_(abortSelf) {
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

    bool CanAbortLowerPriority() const noexcept override {
        return abortLowerPriority_;
    }

    bool CanAbortSelf() const noexcept override {
        return abortSelf_;
    }

private:
    TestMemoryShape memory_;
    bool abortLowerPriority_;
    bool abortSelf_;
};

} // namespace rocks::ai_fixture
