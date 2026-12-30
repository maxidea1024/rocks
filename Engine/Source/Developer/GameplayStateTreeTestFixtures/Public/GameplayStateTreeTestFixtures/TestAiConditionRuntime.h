#pragma once

#include <StateTree/Runtime/StateTreeRuntimeCondition.h>

namespace rocks::gameplay_state_tree_fixture {

// TestAiCondition의 실행 노드다.
class TestAiConditionRuntime final : public StateTreeRuntimeCondition {
public:
    bool TestCondition(StateTreeExecutionContext&) const noexcept override {
        return true;
    }
};

} // namespace rocks::gameplay_state_tree_fixture
