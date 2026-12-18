#pragma once

#include <Base/Types.h>
#include <StateTree/Runtime/StateTreeRuntimeEvaluator.h>
#include <StateTreeTestFixtures/TestCallLog.h>

namespace rocks::state_tree_fixture {

// ProbeEvaluator 실행 노드다. TreeStart·TreeStop·Tick을 기록한다.
class ProbeEvaluatorRuntime final : public StateTreeRuntimeEvaluator {
public:
    ProbeEvaluatorRuntime(TestCallLog* log, int32* live) noexcept;
    ~ProbeEvaluatorRuntime() noexcept override;

    void TreeStart(StateTreeExecutionContext& context) const noexcept override;
    void TreeStop(StateTreeExecutionContext& context) const noexcept override;
    void Tick(StateTreeExecutionContext& context, float deltaTime) const noexcept override;

private:
    TestCallLog* log_;
    int32* live_;
};

} // namespace rocks::state_tree_fixture
