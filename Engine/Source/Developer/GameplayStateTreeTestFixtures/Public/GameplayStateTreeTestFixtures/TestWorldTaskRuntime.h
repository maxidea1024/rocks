#pragma once

#include <GameplayStateTree/StateTreeWorldAccess.h>
#include <StateTree/Runtime/StateTreeRuntimeTask.h>

namespace rocks::gameplay_state_tree_fixture {

// TestWorldTask의 실행 노드다(계속 돈다).
class TestWorldTaskRuntime final : public StateTreeRuntimeTask {
public:
    explicit TestWorldTaskRuntime(const StateTreeWorldAccess** seen) noexcept : seen_(seen) {
    }

    StateTreeRunStatus EnterState(StateTreeExecutionContext& context,
                                  const StateTreeTransitionResult&) const noexcept override {
        if (seen_ != nullptr) {
            *seen_ = &StateTreeWorldAccess::Of(context);
        }

        return StateTreeRunStatus::Running;
    }

private:
    const StateTreeWorldAccess** seen_;
};

} // namespace rocks::gameplay_state_tree_fixture
