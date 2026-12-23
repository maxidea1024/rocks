#pragma once

#include <Base/Types.h>
#include <StateTree/Runtime/StateTreeRuntimeTask.h>
#include <StateTreeTestFixtures/PropertyRefCallback.h>

namespace rocks::state_tree_fixture {

// PropertyRefTask 실행 노드다.
class PropertyRefTaskRuntime final : public StateTreeRuntimeTask {
public:
    PropertyRefTaskRuntime(int32* live, PropertyRefCallback* callback) noexcept;
    ~PropertyRefTaskRuntime() noexcept override;

    StateTreeRunStatus
    EnterState(StateTreeExecutionContext& context,
               const StateTreeTransitionResult& transition) const noexcept override;
    void ExitState(StateTreeExecutionContext& context,
                   const StateTreeTransitionResult& transition) const noexcept override;
    StateTreeRunStatus Tick(StateTreeExecutionContext& context,
                            float deltaTime) const noexcept override;

private:
    int32* live_;
    PropertyRefCallback* callback_;
};

} // namespace rocks::state_tree_fixture
