#pragma once

#include <Base/Types.h>
#include <StateTree/Runtime/StateTreeRuntimeTask.h>

namespace rocks::state_tree_fixture {

// 시험 task 실행 노드다. live가 있으면 생존 수를 센다(실패 뒤 누수 확인).
class TestTaskRuntime final : public StateTreeRuntimeTask {
public:
    explicit TestTaskRuntime(int32* live) noexcept : live_(live) {
        if (live_ != nullptr) {
            ++*live_;
        }
    }

    ~TestTaskRuntime() noexcept override {
        if (live_ != nullptr) {
            --*live_;
        }
    }

private:
    int32* live_;
};

} // namespace rocks::state_tree_fixture
