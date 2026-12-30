#pragma once

#include <Base/Types.h>
#include <StateTree/Runtime/StateTreeRuntimeTask.h>
#include <StateTree/StateTreeExternalDataHandle.h>
#include <StateTreeTestFixtures/TestDataCallback.h>

namespace rocks::state_tree_fixture {

// TestExternalDataTask 실행 노드다. 연결한 handle을 쥐고 콜백에서 callback에 넘긴다.
class TestExternalDataTaskRuntime final : public StateTreeRuntimeTask {
public:
    TestExternalDataTaskRuntime(int32* live, StateTreeExternalDataHandle first,
                                StateTreeExternalDataHandle second,
                                TestDataCallback* callback) noexcept;
    ~TestExternalDataTaskRuntime() noexcept override;

    StateTreeRunStatus
    EnterState(StateTreeExecutionContext& context,
               const StateTreeTransitionResult& transition) const noexcept override;
    StateTreeRunStatus Tick(StateTreeExecutionContext& context,
                            float deltaTime) const noexcept override;

    const StateTreeExternalDataHandle& First() const noexcept {
        return first_;
    }

    const StateTreeExternalDataHandle& Second() const noexcept {
        return second_;
    }

private:
    int32* live_;
    StateTreeExternalDataHandle first_;
    StateTreeExternalDataHandle second_;
    TestDataCallback* callback_;
};

} // namespace rocks::state_tree_fixture
