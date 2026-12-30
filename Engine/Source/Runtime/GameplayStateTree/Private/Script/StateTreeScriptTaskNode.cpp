#include "../GameplayStateTreeLog.h"
#include "StateTreeScriptInstance.h"
#include "StateTreeScriptRuntimeTask.h"

#include <Core/Move.h>
#include <GameplayStateTree/Script/StateTreeScriptTask.generated.h>
#include <GameplayStateTree/Script/StateTreeScriptTaskInstanceData.generated.h>
#include <GameplayStateTree/Script/StateTreeScriptTaskNode.h>
#include <StateTree/Execution/StateTreeActiveListener.h>
#include <StateTree/StateTreeBuildContext.h>
#include <StateTree/StateTreeTemplate.h>

// 스크립트 task 노드다(UE StateTreeTaskBlueprintBase.cpp의 FStateTreeBlueprintTaskWrapper —
// Docs/Design/StateTree 13.5–13.7절).
namespace rocks {

namespace {

using TaskNodeData = StateTreeScriptTaskInstanceData;
using TaskFunction = StateTreeScriptRuntimeTask::Function;

// TaskFunction의 순서와 같다.
constexpr StringView TaskFunctionNames[] = {"ReceiveEnterState", "ReceiveExitState",
                                            "ReceiveStateCompleted", "ReceiveTick",
                                            "ReceiveDelegate"};

constexpr usize TaskFunctionIndex(TaskFunction function) noexcept {
    return static_cast<usize>(function);
}

StateTreeScriptTransition ToScript(const StateTreeTransitionResult& transition) noexcept {
    StateTreeScriptTransition result;
    result.changeType = transition.changeType;
    result.currentRunStatus = transition.currentRunStatus;
    result.priority = transition.priority;
    return result;
}

} // namespace

// --- 에셋 노드 ---

Result<UniquePtr<StateTreeRuntimeNode>>
StateTreeScriptTaskNode::CreateRuntimeNode(StateTreeBuildContext& context) const noexcept {
    const StateTreeScriptNodeSetup::Request request{scriptClass.Id(),
                                                    TypeIdOf<StateTreeScriptTask>(),
                                                    "StateTreeScriptTask",
                                                    StateTreeScriptRuntimeTask::FunctionNames(),
                                                    instance.inputs,
                                                    &instance.outputs,
                                                    instance.references.View(),
                                                    stateLinks.View()};
    auto setup = StateTreeScriptNodeSetup::Make(context, request);
    if (!setup) {
        return Result<UniquePtr<StateTreeRuntimeNode>>::Failure(setup.Error());
    }

    using Setup = StateTreeScriptNodeSetup;
    if (auto named = Setup::CheckNames(context, "dispatcher", instance.dispatchers.View());
        !named) {
        return Result<UniquePtr<StateTreeRuntimeNode>>::Failure(named.Error());
    }

    if (auto named = Setup::CheckNames(context, "listener", instance.listeners.View()); !named) {
        return Result<UniquePtr<StateTreeRuntimeNode>>::Failure(named.Error());
    }

    return context.MakeNode<StateTreeScriptRuntimeTask>(Move(setup.Value()), *this);
}

StateTreeInstanceDefaults StateTreeScriptTaskNode::InstanceDefaults() const noexcept {
    return StateTreeInstanceDefaults::Of(instance);
}

// --- 실행 노드 ---

StateTreeScriptRuntimeTask::StateTreeScriptRuntimeTask(StateTreeScriptNodeSetup setup,
                                                       const StateTreeScriptTaskNode& node) noexcept
    : setup_(Move(setup)) {
    shouldStateChangeOnReselect_ = node.shouldStateChangeOnReselect;
    shouldCallTick_ = node.shouldCallTick;
    shouldCallTickOnlyOnEvents_ = node.shouldCallTickOnlyOnEvents;
    shouldCopyBoundPropertiesOnTick_ = node.shouldCopyBoundPropertiesOnTick;
    shouldCopyBoundPropertiesOnExitState_ = node.shouldCopyBoundPropertiesOnExitState;
}

Span<const StringView> StateTreeScriptRuntimeTask::FunctionNames() noexcept {
    return TaskFunctionNames;
}

template <class Invoke>
StateTreeRunStatus
StateTreeScriptRuntimeTask::CallForStatus(StateTreeExecutionContext& context, TaskNodeData& data,
                                          TaskFunction function, Invoke&& invoke) const noexcept {
    // 부르는 동안 놓이지 않게 붙잡는다.
    const SharedPtr<StateTreeScriptInstance> object = data.object;
    StateTreeRunStatus status = StateTreeRunStatus::Running;
    const StateTreeScriptCall called = object->Call<StateTreeScriptTask>(
        context, *this, setup_, TaskFunctionIndex(function),
        TaskFunctionNames[TaskFunctionIndex(function)], [&](StateTreeScriptTask& task) noexcept {
            StateTreeScriptCallState& call = task.CallState();
            call.collectsStatus = true;
            const auto outcome = invoke(task);
            call.collectsStatus = false;
            status = call.runStatus;
            return outcome;
        });
    object->ReadOutputs(context, *this, data.outputs);
    return called == StateTreeScriptCall::Failed ? StateTreeRunStatus::Failed : status;
}

StateTreeRunStatus
StateTreeScriptRuntimeTask::EnterState(StateTreeExecutionContext& context,
                                       const StateTreeTransitionResult& transition) const noexcept {
    auto& data = *context.InstanceDataAs<TaskNodeData>(*this);
    if (data.object) {
        // 유지 전환으로 다시 들어왔다. 스크립트가 바꾼 나머지 값은 그대로 둔다.
        static_cast<void>(data.object->WriteInputs(context, *this, data.inputs, &setup_));
    } else {
        data.object =
            StateTreeScriptInstance::Make(context, *this, setup_, data.inputs, &data.outputs, true);
        if (!data.object) {
            return StateTreeRunStatus::Failed;
        }
    }

    data.object->Bind(context, *this, *this);
    if (!Listen(context, data)) {
        // 들어가기를 받지 못한 스크립트에 나가기나 delegate가 오지 않게 한다.
        data.object->Unbind();
        data.object.Reset();
        return StateTreeRunStatus::Failed;
    }

    return CallForStatus(
        context, data, TaskFunction::EnterState, [&](StateTreeScriptTask& task) noexcept {
            return GeneratedType<StateTreeScriptTask>::RocksScriptCall_ReceiveEnterState(
                task, ToScript(transition));
        });
}

StateTreeRunStatus StateTreeScriptRuntimeTask::Tick(StateTreeExecutionContext& context,
                                                    float deltaTime) const noexcept {
    auto& data = *context.InstanceDataAs<TaskNodeData>(*this);
    if (!data.object) {
        return StateTreeRunStatus::Failed;
    }

    if (shouldCopyBoundPropertiesOnTick_) {
        static_cast<void>(data.object->WriteInputs(context, *this, data.inputs, &setup_));
    }

    return CallForStatus(
        context, data, TaskFunction::Tick, [&](StateTreeScriptTask& task) noexcept {
            return GeneratedType<StateTreeScriptTask>::RocksScriptCall_ReceiveTick(task, deltaTime);
        });
}

void StateTreeScriptRuntimeTask::StateCompleted(StateTreeExecutionContext& context,
                                                StateTreeRunStatus completionStatus,
                                                const StateTreeActiveStates&) const noexcept {
    auto& data = *context.InstanceDataAs<TaskNodeData>(*this);
    const SharedPtr<StateTreeScriptInstance> object = data.object;
    if (!object) {
        return;
    }

    static_cast<void>(object->Call<StateTreeScriptTask>(
        context, *this, setup_, TaskFunctionIndex(TaskFunction::StateCompleted),
        TaskFunctionNames[TaskFunctionIndex(TaskFunction::StateCompleted)],
        [&](StateTreeScriptTask& task) noexcept {
            return GeneratedType<StateTreeScriptTask>::RocksScriptCall_ReceiveStateCompleted(
                task, completionStatus);
        }));
    PullOutputs(context);
}

void StateTreeScriptRuntimeTask::ExitState(
    StateTreeExecutionContext& context,
    const StateTreeTransitionResult& transition) const noexcept {
    auto& data = *context.InstanceDataAs<TaskNodeData>(*this);
    const SharedPtr<StateTreeScriptInstance> object = data.object;
    if (!object) {
        return;
    }

    if (shouldCopyBoundPropertiesOnExitState_) {
        static_cast<void>(object->WriteInputs(context, *this, data.inputs, &setup_));
    }

    static_cast<void>(object->Call<StateTreeScriptTask>(
        context, *this, setup_, TaskFunctionIndex(TaskFunction::ExitState),
        TaskFunctionNames[TaskFunctionIndex(TaskFunction::ExitState)],
        [&](StateTreeScriptTask& task) noexcept {
            return GeneratedType<StateTreeScriptTask>::RocksScriptCall_ReceiveExitState(
                task, ToScript(transition));
        }));
    object->CancelPending();
    object->Unbind();
    object->ReadOutputs(context, *this, data.outputs);
}

StateTreeScriptHost::References
StateTreeScriptRuntimeTask::FindReferences(StateTreeExecutionContext& context) const noexcept {
    const auto& data = *context.InstanceDataAs<TaskNodeData>(*this);
    return {data.object, data.references.View()};
}

void StateTreeScriptRuntimeTask::PullOutputs(StateTreeExecutionContext& context) const noexcept {
    auto& data = *context.InstanceDataAs<TaskNodeData>(*this);
    if (data.object) {
        data.object->ReadOutputs(context, *this, data.outputs);
        // 실행기는 들어가기·tick·나가기 뒤에만 복사한다. 건너뛴 복사는 실행기가 알린다.
        static_cast<void>(context.CopyOutputBindings());
    }
}

bool StateTreeScriptRuntimeTask::Listen(StateTreeExecutionContext& context,
                                        const TaskNodeData& data) const noexcept {
    for (usize index = 0; index < data.listeners.Size(); ++index) {
        const StateTreeScriptListener& entry = data.listeners[index];
        const Result<void> bound = context.BindDelegate(
            entry.listener, StateTreeDelegateCallback::CreateLambda(
                                [this, index](StateTreeExecutionContext& now) noexcept {
                                    OnDelegate(now, index);
                                }));
        if (!bound) {
            Log::Error(LogGameplayStateTree,
                       "State Tree ({Asset}) script node {Node} could not listen to {Name} "
                       "({Code})",
                       context.CurrentTemplate()->AssetName(), NodeName(), entry.name.View(),
                       ErrorCodeName(bound.Error()));
            return false;
        }
    }

    return true;
}

void StateTreeScriptRuntimeTask::OnDelegate(StateTreeExecutionContext& context,
                                            usize index) const noexcept {
    auto& data = *context.InstanceDataAs<TaskNodeData>(*this);
    // 부르는 동안 놓이지 않게 붙잡는다.
    const SharedPtr<StateTreeScriptInstance> object = data.object;
    if (!object) {
        return;
    }

    const StringView name = data.listeners[index].name.View();
    static_cast<void>(object->Call<StateTreeScriptTask>(
        context, *this, setup_, TaskFunctionIndex(TaskFunction::Delegate),
        TaskFunctionNames[TaskFunctionIndex(TaskFunction::Delegate)],
        [&](StateTreeScriptTask& task) noexcept {
            return GeneratedType<StateTreeScriptTask>::RocksScriptCall_ReceiveDelegate(task, name);
        }));
    PullOutputs(context);
}

void StateTreeScriptRuntimeTask::Finish(StateTreeExecutionContext& context,
                                        bool success) const noexcept {
    PullOutputs(context);
    context.FinishTask(*this, success ? StateTreeFinishTaskType::Succeeded
                                      : StateTreeFinishTaskType::Failed);
}

} // namespace rocks
