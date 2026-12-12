#pragma once

#include <Ai/BehaviorTree/Runtime/BtRuntimeTask.h>
#include <Ai/Blackboard/BlackboardTypes.h>
#include <AiTestFixtures/TestMemoryShape.h>

namespace rocks::ai_fixture {

// TestTask의 실행 노드다(memory 크기·정렬과 푼 key를 가진다).
class TestTaskRuntime final : public BtRuntimeTask {
public:
    TestTaskRuntime(TestMemoryShape memory, bool useTickIntervals, BlackboardKey key) noexcept
        : memory_(memory), key_(key) {
        tickIntervals_ = useTickIntervals;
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

    BlackboardKey Key() const noexcept {
        return key_;
    }

private:
    TestMemoryShape memory_;
    BlackboardKey key_;
};

} // namespace rocks::ai_fixture
