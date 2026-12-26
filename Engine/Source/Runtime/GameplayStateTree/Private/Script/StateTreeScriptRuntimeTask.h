#pragma once

#include "StateTreeScriptHost.h"
#include "StateTreeScriptNodeSetup.h"

#include <StateTree/Runtime/StateTreeRuntimeTask.h>

namespace rocks {

class StateTreeScriptTaskNode;
struct StateTreeScriptTaskInstanceData;

// Sparks 클래스로 동작하는 task의 실행 노드다(UE FStateTreeBlueprintTaskWrapper의 실행 몫 —
// Docs/Design/StateTree 13.5·13.6절). 객체는 instance data에 있다.
class StateTreeScriptRuntimeTask final : public StateTreeRuntimeTask, public StateTreeScriptHost {
public:
    StateTreeScriptRuntimeTask(StateTreeScriptNodeSetup setup,
                               const StateTreeScriptTaskNode& node) noexcept;

    // 이 실행 노드가 부르는 재정의의 번호다. FunctionNames의 순서와 같다.
    enum class Function : uint8 {
        EnterState,
        ExitState,
        StateCompleted,
        Tick,
        Delegate
    };

    static Span<const StringView> FunctionNames() noexcept;

    StateTreeRunStatus
    EnterState(StateTreeExecutionContext& context,
               const StateTreeTransitionResult& transition) const noexcept override;
    void ExitState(StateTreeExecutionContext& context,
                   const StateTreeTransitionResult& transition) const noexcept override;
    void StateCompleted(StateTreeExecutionContext& context, StateTreeRunStatus completionStatus,
                        const StateTreeActiveStates& completedActiveStates) const noexcept override;
    StateTreeRunStatus Tick(StateTreeExecutionContext& context,
                            float deltaTime) const noexcept override;

    const StateTreeScriptNodeSetup& Setup() const noexcept override {
        return setup_;
    }

    References FindReferences(StateTreeExecutionContext& context) const noexcept override;
    void PullOutputs(StateTreeExecutionContext& context) const noexcept override;

    // 호출 밖의 FinishTask다. 출력을 읽어 두고 task를 끝낸다.
    void Finish(StateTreeExecutionContext& context, bool success) const noexcept;

private:
    // EnterState나 Tick의 재정의를 부르고 그동안의 FinishTask를 모은 결과다.
    template <class Invoke>
    StateTreeRunStatus CallForStatus(StateTreeExecutionContext& context,
                                     StateTreeScriptTaskInstanceData& data, Function function,
                                     Invoke&& invoke) const noexcept;

    // 이은 listener를 모두 묶는다. 묶지 못하면 Error 뒤 거짓이다.
    bool Listen(StateTreeExecutionContext& context,
                const StateTreeScriptTaskInstanceData& data) const noexcept;
    // listeners의 index번째가 듣는 delegate가 왔다.
    void OnDelegate(StateTreeExecutionContext& context, usize index) const noexcept;

    StateTreeScriptNodeSetup setup_;
};

} // namespace rocks
