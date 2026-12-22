#pragma once

#include <Base/Types.h>
#include <StateTree/Runtime/StateTreeRuntimeConsideration.h>
#include <StateTreeTestFixtures/PropertyRefCallback.h>
#include <StateTreeTestFixtures/TestCallLog.h>

namespace rocks::state_tree_fixture {

class ProbeConsideration;

// ProbeConsideration 실행 노드다. 점수 매기기를 기록한다.
class ProbeConsiderationRuntime final : public StateTreeRuntimeConsideration {
public:
    explicit ProbeConsiderationRuntime(const ProbeConsideration& source) noexcept;
    ~ProbeConsiderationRuntime() noexcept override;

protected:
    float Score(StateTreeExecutionContext& context) const noexcept override;

private:
    TestCallLog* log_;
    int32* live_;
    PropertyRefCallback* callback_;
    float score_;
    bool scoreFromValue_;
    bool allocating_;
};

} // namespace rocks::state_tree_fixture
