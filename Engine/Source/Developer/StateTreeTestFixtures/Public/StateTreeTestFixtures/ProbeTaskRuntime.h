#pragma once

#include <Base/Types.h>
#include <StateTree/Runtime/StateTreeRuntimeTask.h>
#include <StateTreeTestFixtures/ProbeStopPoint.h>
#include <StateTreeTestFixtures/TestCallLog.h>

namespace rocks {
class PropertyBag;
} // namespace rocks

namespace rocks::state_tree_fixture {

class ProbeTask;
class PropertyRefCallback;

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
    // point 콜백의 끝내기·요청·Stop·다시 부르기를 이 순서로 한다.
    void ActAt(StateTreeExecutionContext& context, ProbeStopPoint point) const noexcept;
    void FinishAt(StateTreeExecutionContext& context) const noexcept;
    void RequestAt(StateTreeExecutionContext& context) const noexcept;
    void Notify(StateTreeExecutionContext& context, TestCall call) const noexcept;

    TestCallLog* log_;
    int32* live_;
    StateTreeRunStatus enterResult_;
    StateTreeRunStatus tickResult_;
    int32 ticksBeforeResult_;
    ProbeStopPoint stopIn_;
    StateTreeRunStatus stopStatus_;
    ProbeStopPoint restartIn_;
    bool restartSplit_;
    ProbeStopPoint finishIn_;
    StateTreeFinishTaskType finishType_;
    bool finishTwice_;
    StateTreeFinishTaskType finishSecondType_;
    ProbeStopPoint requestIn_;
    StateTreeTransitionPriority requestPriority_;
    StateTreeSelectionFallback requestFallback_;
    int32 requestCount_;
    bool freshContext_;
    const StateTreeStateHandle* requestTarget_;
    const StateTreeRuntimeTask* const* finishOther_;
    const PropertyBag* newGlobalParameters_;
    PropertyRefCallback* callback_;
};

} // namespace rocks::state_tree_fixture
