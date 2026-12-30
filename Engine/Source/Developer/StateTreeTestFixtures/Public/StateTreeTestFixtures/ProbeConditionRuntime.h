#pragma once

#include <Base/Types.h>
#include <Object/PropertyBag.h>
#include <StateTree/Runtime/StateTreeRuntimeCondition.h>
#include <StateTreeTestFixtures/TestCallLog.h>

namespace rocks::state_tree_fixture {

class ProbeCondition;

// ProbeCondition 실행 노드다. 평가와 상태 변화 event를 기록한다.
class ProbeConditionRuntime final : public StateTreeRuntimeCondition {
public:
    explicit ProbeConditionRuntime(const ProbeCondition& source) noexcept;
    ~ProbeConditionRuntime() noexcept override;

    bool TestCondition(StateTreeExecutionContext& context) const noexcept override;
    void EnterState(StateTreeExecutionContext& context,
                    const StateTreeTransitionResult& transition) const noexcept override;
    void ExitState(StateTreeExecutionContext& context,
                   const StateTreeTransitionResult& transition) const noexcept override;
    void StateCompleted(StateTreeExecutionContext& context, StateTreeRunStatus completionStatus,
                        const StateTreeActiveStates& completedActiveStates) const noexcept override;

private:
    // 지금 instance의 value 칸이다(instance 형식은 allocating_로 고른다).
    int32* InstanceValue(StateTreeExecutionContext& context) const noexcept;

    TestCallLog* log_;
    int32* live_;
    const bool* resultSource_;
    bool result_;
    bool compareValue_;
    int32 expectedValue_;
    bool allocating_;
    bool requestInTest_;
    bool requestFresh_;
    const StateTreeStateHandle* requestTarget_;
    const PropertyBag* newGlobalParameters_;
};

} // namespace rocks::state_tree_fixture
