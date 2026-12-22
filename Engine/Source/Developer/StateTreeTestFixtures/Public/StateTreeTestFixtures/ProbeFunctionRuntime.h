#pragma once

#include <Base/Types.h>
#include <StateTree/Runtime/StateTreeRuntimePropertyFunction.h>
#include <StateTreeTestFixtures/PropertyRefCallback.h>
#include <StateTreeTestFixtures/TestCallLog.h>

namespace rocks::state_tree_fixture {

class ProbeFunction;

// ProbeFunction 실행 노드다. 계산한 result를 기록한다.
class ProbeFunctionRuntime final : public StateTreeRuntimePropertyFunction {
public:
    explicit ProbeFunctionRuntime(const ProbeFunction& source) noexcept;
    ~ProbeFunctionRuntime() noexcept override;

    void Execute(StateTreeExecutionContext& context) const noexcept override;

private:
    TestCallLog* log_;
    int32* live_;
    PropertyRefCallback* callback_;
    bool computes_;
};

} // namespace rocks::state_tree_fixture
