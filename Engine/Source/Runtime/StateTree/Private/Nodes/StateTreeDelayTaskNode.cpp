#include "../StateTreeLog.h"

#include <Core/Math/MathUtility.h>
#include <StateTree/Execution/StateTreeExecutionContext.h>
#include <StateTree/Execution/StateTreeScheduledTick.h>
#include <StateTree/Runtime/StateTreeRuntimeTask.h>
#include <StateTree/StateTreeBuildContext.h>
#include <StateTree/StateTreeTemplate.h>
#include <StateTree/Tasks/StateTreeDelayTask.h>
#include <StateTree/Tasks/StateTreeDelayTaskInstanceData.generated.h>

// Delay task다(UE StateTreeDelayTask.cpp — Docs/Design/StateTree 11.15절).
namespace rocks {

namespace {

class StateTreeDelayRuntimeTask final : public StateTreeRuntimeTask {
public:
    StateTreeDelayRuntimeTask() noexcept {
        // 깨는 때는 요청으로 정한다.
        consideredForScheduling_ = false;
        shouldCopyBoundPropertiesOnTick_ = false;
        shouldCopyBoundPropertiesOnExitState_ = false;
    }

    StateTreeRunStatus EnterState(StateTreeExecutionContext& context,
                                  const StateTreeTransitionResult&) const noexcept override {
        auto& data = *context.InstanceDataAs<StateTreeDelayTaskInstanceData>(*this);
        if (data.runForever) {
            return StateTreeRunStatus::Running;
        }

        const float low = math::Max(0.0f, data.duration - data.randomDeviation);
        const float width = data.duration + data.randomDeviation - low;
        if (!math::IsFinite(low) || !math::IsFinite(width)) {
            Log::Error(LogStateTree,
                       "State Tree ({Asset}) node ({Node}) needs a finite duration, but got "
                       "{Duration} with deviation {Deviation}",
                       context.CurrentTemplate()->AssetName(), NodeName(), data.duration,
                       data.randomDeviation);
            return StateTreeRunStatus::Failed;
        }

        // 편차가 0이어도 뽑는다. 값에 따라 뒤의 난수 순서가 달라지지 않는다.
        data.remainingTime = math::Max(0.0f, low + width * context.Random().NextFloat01());
        auto added =
            context.AddScheduledTickRequest(StateTreeScheduledTick::After(data.remainingTime));
        if (!added) {
            Log::Error(
                LogStateTree, "State Tree ({Asset}) node ({Node}) can't schedule its tick ({Code})",
                context.CurrentTemplate()->AssetName(), NodeName(), ErrorCodeName(added.Error()));
            return StateTreeRunStatus::Failed;
        }

        data.scheduledTick = added.Value();
        return StateTreeRunStatus::Running;
    }

    StateTreeRunStatus Tick(StateTreeExecutionContext& context,
                            float deltaTime) const noexcept override {
        auto& data = *context.InstanceDataAs<StateTreeDelayTaskInstanceData>(*this);
        if (data.runForever) {
            return StateTreeRunStatus::Running;
        }

        data.remainingTime -= deltaTime;
        if (data.remainingTime <= 0.0f) {
            RemoveRequest(context, data);
            return StateTreeRunStatus::Succeeded;
        }

        static_cast<void>(context.UpdateScheduledTickRequest(
            data.scheduledTick, StateTreeScheduledTick::After(data.remainingTime)));
        return StateTreeRunStatus::Running;
    }

    void ExitState(StateTreeExecutionContext& context,
                   const StateTreeTransitionResult&) const noexcept override {
        RemoveRequest(context, *context.InstanceDataAs<StateTreeDelayTaskInstanceData>(*this));
    }

private:
    static void RemoveRequest(StateTreeExecutionContext& context,
                              StateTreeDelayTaskInstanceData& data) noexcept {
        static_cast<void>(context.RemoveScheduledTickRequest(data.scheduledTick));
        data.scheduledTick = StateTreeScheduledTickHandle{};
    }
};

} // namespace

Result<UniquePtr<StateTreeRuntimeNode>>
StateTreeDelayTask::CreateRuntimeNode(StateTreeBuildContext& context) const noexcept {
    return context.MakeNode<StateTreeDelayRuntimeTask>();
}

StateTreeInstanceDefaults StateTreeDelayTask::InstanceDefaults() const noexcept {
    return StateTreeInstanceDefaults::Of(instance);
}

} // namespace rocks
