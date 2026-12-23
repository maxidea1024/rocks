#include "../Execution/StateTreeParallelRun.h"
#include "../StateTreeLog.h"

#include <Core/Move.h>
#include <StateTree/Runtime/StateTreeRuntimeTask.h>
#include <StateTree/StateTree.h>
#include <StateTree/StateTreeBuildContext.h>
#include <StateTree/StateTreeLinker.h>
#include <StateTree/Tasks/StateTreeRunParallelStateTreeTask.h>
#include <StateTree/Tasks/StateTreeRunParallelStateTreeTaskInstanceData.generated.h>

// RunParallelStateTree task다(UE StateTreeRunParallelStateTreeTask.cpp — Docs/Design/StateTree
// 11.17절).
namespace rocks {

namespace {

using InstanceData = StateTreeRunParallelStateTreeTaskInstanceData;

class StateTreeRunParallelRuntimeTask final : public StateTreeRuntimeTask {
public:
    explicit StateTreeRunParallelRuntimeTask(const StateTreeRunParallelStateTreeTask& task) noexcept
        : asset_(task.stateTree.asset.Handle()), overrideTag_(task.stateTreeOverrideTag) {
        shouldCopyBoundPropertiesOnTick_ = task.copyParametersOnTick;
        shouldCopyBoundPropertiesOnExitState_ = task.copyParametersOnExitState;
        shouldAffectTransitions_ = true;
        // 깨는 때는 요청으로 정한다.
        consideredForScheduling_ = false;
    }

    StateTreeRunStatus EnterState(StateTreeExecutionContext& context,
                                  const StateTreeTransitionResult&) const noexcept override {
        auto& data = *context.InstanceDataAs<InstanceData>(*this);
        const StateTreeParallelRun::Request request{asset_, overrideTag_, data.parameters,
                                                    NodeName()};
        return StateTreeParallelRun::Start(context, request, data.run);
    }

    StateTreeRunStatus Tick(StateTreeExecutionContext& context,
                            float deltaTime) const noexcept override {
        auto& data = *context.InstanceDataAs<InstanceData>(*this);
        if (!data.run || (shouldCopyBoundPropertiesOnTick_ &&
                          !data.run->UpdateParameters(context, data.parameters, NodeName()))) {
            return StateTreeRunStatus::Failed;
        }

        return data.run->Tick(context, deltaTime);
    }

    void TriggerTransitions(StateTreeExecutionContext& context) const noexcept override {
        auto& data = *context.InstanceDataAs<InstanceData>(*this);
        if (data.run) {
            data.run->TriggerTransitions(context, *this);
        }
    }

    void ExitState(StateTreeExecutionContext& context,
                   const StateTreeTransitionResult&) const noexcept override {
        auto& data = *context.InstanceDataAs<InstanceData>(*this);
        if (data.run) {
            if (shouldCopyBoundPropertiesOnExitState_) {
                // 옮기지 못해도 알린 뒤 멈춘다.
                static_cast<void>(data.run->UpdateParameters(context, data.parameters, NodeName()));
            }

            data.run->Stop(context, NodeName());
            data.run.Reset();
        }
    }

private:
    ObjectHandle asset_;
    tags::Tag overrideTag_;
};

} // namespace

Result<UniquePtr<StateTreeRuntimeNode>> StateTreeRunParallelStateTreeTask::CreateRuntimeNode(
    StateTreeBuildContext& context) const noexcept {
    const ObjectHandle asset = stateTree.asset.Handle();
    if (!asset.IsNull()) {
        if (auto linked = context.Linker().LinkTree(asset); !linked) {
            return Result<UniquePtr<StateTreeRuntimeNode>>::Failure(linked.Error());
        }
    } else if (stateTreeOverrideTag.id == Guid{}) {
        Log::Warning(LogStateTree,
                     "State Tree ({Asset}) node ({Node}) has no state tree and no tag to override "
                     "it, it always fails",
                     context.TreeName(), context.NodeName());
    }

    return context.MakeNode<StateTreeRunParallelRuntimeTask>(*this);
}

StateTreeInstanceDefaults StateTreeRunParallelStateTreeTask::InstanceDefaults() const noexcept {
    return StateTreeInstanceDefaults::Of(instance_);
}

Result<void> StateTreeRunParallelStateTreeTask::CompileInstance(StateTreeBuildContext& context,
                                                                void* instance) const noexcept {
    const ObjectHandle asset = stateTree.asset.Handle();
    if (asset.IsNull()) {
        return Result<void>::Success();
    }

    auto parameters = context.Linker().LinkTreeParameters(asset, stateTree.parameters,
                                                          stateTree.parameterOverrides.View());
    if (!parameters) {
        return Result<void>::Failure(parameters.Error());
    }

    static_cast<InstanceData*>(instance)->parameters = Move(parameters.Value());
    return Result<void>::Success();
}

} // namespace rocks
