#pragma once

#include <Base/Types.h>
#include <StateTree/Runtime/StateTreeRuntimeCondition.h>

namespace rocks::state_tree_fixture {

// 시험 condition 실행 노드다. live가 있으면 생존 수를 세고, stateChangeEvents가 상태 변화 event
// 표지(UE bHasShouldCallStateChangeEvents)를 정한다.
class TestConditionRuntime final : public StateTreeRuntimeCondition {
public:
    TestConditionRuntime(int32* live, bool stateChangeEvents) noexcept : live_(live) {
        shouldCallStateChangeEvents_ = stateChangeEvents;
        if (live_ != nullptr) {
            ++*live_;
        }
    }

    ~TestConditionRuntime() noexcept override {
        if (live_ != nullptr) {
            --*live_;
        }
    }

private:
    int32* live_;
};

} // namespace rocks::state_tree_fixture
