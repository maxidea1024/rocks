#pragma once

#include <Base/Types.h>
#include <StateTree/Runtime/StateTreeRuntimeCondition.h>
#include <StateTreeTestFixtures/PropertyRefCallback.h>

namespace rocks::state_tree_fixture {

// PropertyRefCondition 실행 노드다.
class PropertyRefConditionRuntime final : public StateTreeRuntimeCondition {
public:
    PropertyRefConditionRuntime(int32* live, PropertyRefCallback* callback) noexcept;
    ~PropertyRefConditionRuntime() noexcept override;

    bool TestCondition(StateTreeExecutionContext& context) const noexcept override;

private:
    int32* live_;
    PropertyRefCallback* callback_;
};

} // namespace rocks::state_tree_fixture
