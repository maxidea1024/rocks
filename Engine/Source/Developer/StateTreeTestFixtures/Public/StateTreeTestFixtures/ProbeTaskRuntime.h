#pragma once

#include <Base/Types.h>
#include <StateTree/Runtime/StateTreeRuntimeTask.h>
#include <StateTreeTestFixtures/ProbeStopPoint.h>
#include <StateTreeTestFixtures/TestCallLog.h>

namespace rocks::state_tree_fixture {

class ProbeTask;

// ProbeTask 실행 노드다. 에셋 값을 복사해 두고 콜백을 기록한다.
class ProbeTaskRuntime final : public StateTreeRuntimeTask {
public:
    explicit ProbeTaskRuntime(const ProbeTask& source) noexcept;
    ~ProbeTaskRuntime() noexcept override;

    StateTreeRunStatus
    EnterState(StateTreeExecutionContext& context,
               const StateTreeTransitionResult& transition) const noexcept override;
    void ExitState(StateTreeExecutionContext& context,
                   const StateTreeTransitionResult& transition) const noexcept override;
    void StateCompleted(StateTreeExecutionContext& context, StateTreeRunStatus completionStatus,
                        const StateTreeActiveStates& completedActiveStates) const noexcept override;
    StateTreeRunStatus Tick(StateTreeExecutionContext& context,
                            float deltaTime) const noexcept override;
    void TriggerTransitions(StateTreeExecutionContext& context) const noexcept override;

private:
    void StopIf(StateTreeExecutionContext& context, ProbeStopPoint point) const noexcept;

    TestCallLog* log_;
    int32* live_;
    StateTreeRunStatus enterResult_;
    StateTreeRunStatus tickResult_;
    int32 ticksBeforeResult_;
    ProbeStopPoint stopIn_;
    StateTreeRunStatus stopStatus_;
    ProbeStopPoint restartIn_;
};

} // namespace rocks::state_tree_fixture
