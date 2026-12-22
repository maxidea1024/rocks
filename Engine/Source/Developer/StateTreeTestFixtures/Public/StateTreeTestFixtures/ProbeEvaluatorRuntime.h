#pragma once

#include <Base/Types.h>
#include <StateTree/Runtime/StateTreeRuntimeEvaluator.h>
#include <StateTreeTestFixtures/TestCallLog.h>

namespace rocks {
class PropertyBag;
} // namespace rocks

namespace rocks::state_tree_fixture {

class ProbeEvaluator;

// ProbeEvaluator 실행 노드다. TreeStart·TreeStop·Tick을 기록한다.
class ProbeEvaluatorRuntime final : public StateTreeRuntimeEvaluator {
public:
    explicit ProbeEvaluatorRuntime(const ProbeEvaluator& source) noexcept;
    ~ProbeEvaluatorRuntime() noexcept override;

    void TreeStart(StateTreeExecutionContext& context) const noexcept override;
    void TreeStop(StateTreeExecutionContext& context) const noexcept override;
    void Tick(StateTreeExecutionContext& context, float deltaTime) const noexcept override;

private:
    TestCallLog* log_;
    int32* live_;
    const PropertyBag* newGlobalParameters_;
};

} // namespace rocks::state_tree_fixture
