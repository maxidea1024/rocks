#pragma once

#include <Ai/BehaviorTree/Runtime/BtRuntimeService.h>
#include <AiTestFixtures/TestMemoryShape.h>

namespace rocks::ai_fixture {

// TestService의 실행 노드다(memory 크기·정렬을 가진다 — service는 tick 간격 special memory를 쓴다).
class TestServiceRuntime final : public BtRuntimeService {
public:
    explicit TestServiceRuntime(TestMemoryShape memory) noexcept : memory_(memory) {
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

private:
    TestMemoryShape memory_;
};

} // namespace rocks::ai_fixture
