#include "GameplayInteractionsLog.h"
#include "InteractionNodeSupport.h"

#include <GameplayInteractions/Tasks/ModifySlotTagTask.h>
#include <GameplayInteractions/Tasks/ModifySlotTagTaskInstanceData.generated.h>
#include <GameplayInteractions/Tasks/SendSlotEventTask.h>
#include <GameplayInteractions/Tasks/SendSlotEventTaskInstanceData.generated.h>
#include <GameplayInteractions/Tasks/SetSlotEnabledTask.h>
#include <GameplayInteractions/Tasks/SetSlotEnabledTaskInstanceData.generated.h>
#include <StateTree/Execution/StateTreeExecutionContext.h>
#include <StateTree/Runtime/StateTreeRuntimeTask.h>

// 자리의 태그와 켜짐을 바꾸거나 event를 보내는 노드다(Docs/Design/SmartObject 6.5절).
namespace rocks {

namespace {

// 정한 때에 자리를 바꾸는 task의 기반이다. 되돌리는 task는 들어갈 때의 자리를 되돌리므로 나가기
// 전에 binding을 다시 읽지 않는다.
class SlotChangeRuntime : public StateTreeRuntimeTask {
protected:
    explicit SlotChangeRuntime(bool runsOnExit) noexcept {
        shouldCallTick_ = false;
        shouldCopyBoundPropertiesOnTick_ = false;
        shouldCopyBoundPropertiesOnExitState_ = runsOnExit;
    }

    static bool RunsOnEnter(InteractionModifyTiming timing) noexcept {
        return timing == InteractionModifyTiming::OnEnter ||
               timing == InteractionModifyTiming::OnEnterUndoOnExit;
    }
};

class ModifySlotTagRuntime final : public SlotChangeRuntime {
public:
    ModifySlotTagRuntime(const tags::Tag& tag, InteractionTagOperation operation,
                         InteractionModifyTiming timing, bool handleExternalStopAsFailure) noexcept
        : SlotChangeRuntime(IsInteractionExitTiming(timing)), tag_(tag),
          adds_(operation == InteractionTagOperation::Add), timing_(timing),
          handleExternalStopAsFailure_(handleExternalStopAsFailure) {
    }

    StateTreeRunStatus EnterState(StateTreeExecutionContext& context,
                                  const StateTreeTransitionResult&) const noexcept override {
        auto& data = *context.InstanceDataAs<ModifySlotTagTaskInstanceData>(*this);
        data.changed = false;
        auto* const objects = OpenInteractionSlot(context, *this, data.targetSlot);
        if (objects == nullptr) {
            return StateTreeRunStatus::Failed;
        }

        if (!RunsOnEnter(timing_)) {
            return StateTreeRunStatus::Running;
        }

        const auto changed = Change(context, *objects, data.targetSlot, adds_);
        data.changed = changed && changed.Value();
        return changed ? StateTreeRunStatus::Running : StateTreeRunStatus::Failed;
    }

    void ExitState(StateTreeExecutionContext& context,
                   const StateTreeTransitionResult& transition) const noexcept override {
        auto& data = *context.InstanceDataAs<ModifySlotTagTaskInstanceData>(*this);
        auto* const objects = InteractionObjects(context);
        // 객체가 먼저 없어졌으면 되돌릴 것도 없다.
        if (objects == nullptr || !objects->IsValid(data.targetSlot)) {
            return;
        }

        if (timing_ == InteractionModifyTiming::OnEnterUndoOnExit) {
            if (data.changed) {
                data.changed = false;
                (void)Change(context, *objects, data.targetSlot, !adds_);
            }
        } else if (RunsOnInteractionExit(timing_, transition, handleExternalStopAsFailure_)) {
            (void)Change(context, *objects, data.targetSlot, adds_);
        }
    }

private:
    Result<bool> Change(const StateTreeExecutionContext& context, SmartObjectSubsystem& objects,
                        SmartObjectSlotHandle slot, bool add) const noexcept {
        auto changed = add ? objects.AddSlotTag(slot, tag_) : objects.RemoveSlotTag(slot, tag_);
        if (!changed) {
            LogInteractionFailure(context, *this, "change a slot tag", changed.Error());
        }

        return changed;
    }

    tags::Tag tag_;
    bool adds_;
    InteractionModifyTiming timing_;
    bool handleExternalStopAsFailure_;
};

class SetSlotEnabledRuntime final : public SlotChangeRuntime {
public:
    SetSlotEnabledRuntime(bool enableSlot, InteractionModifyTiming timing,
                          bool handleExternalStopAsFailure) noexcept
        : SlotChangeRuntime(IsInteractionExitTiming(timing)), enableSlot_(enableSlot),
          timing_(timing), handleExternalStopAsFailure_(handleExternalStopAsFailure) {
    }

    StateTreeRunStatus EnterState(StateTreeExecutionContext& context,
                                  const StateTreeTransitionResult&) const noexcept override {
        auto& data = *context.InstanceDataAs<SetSlotEnabledTaskInstanceData>(*this);
        data.changed = false;
        auto* const objects = OpenInteractionSlot(context, *this, data.targetSlot);
        if (objects == nullptr) {
            return StateTreeRunStatus::Failed;
        }

        if (!RunsOnEnter(timing_)) {
            return StateTreeRunStatus::Running;
        }

        const auto before = Change(context, *objects, data.targetSlot, enableSlot_);
        if (!before) {
            return StateTreeRunStatus::Failed;
        }

        data.wasEnabled = before.Value();
        data.changed = true;
        return StateTreeRunStatus::Running;
    }

    void ExitState(StateTreeExecutionContext& context,
                   const StateTreeTransitionResult& transition) const noexcept override {
        auto& data = *context.InstanceDataAs<SetSlotEnabledTaskInstanceData>(*this);
        auto* const objects = InteractionObjects(context);
        // 객체가 먼저 없어졌으면 되돌릴 것도 없다.
        if (objects == nullptr || !objects->IsValid(data.targetSlot)) {
            return;
        }

        if (timing_ == InteractionModifyTiming::OnEnterUndoOnExit) {
            if (data.changed) {
                data.changed = false;
                (void)Change(context, *objects, data.targetSlot, data.wasEnabled);
            }
        } else if (RunsOnInteractionExit(timing_, transition, handleExternalStopAsFailure_)) {
            (void)Change(context, *objects, data.targetSlot, enableSlot_);
        }
    }

private:
    // 앞의 값을 준다.
    Result<bool> Change(const StateTreeExecutionContext& context, SmartObjectSubsystem& objects,
                        SmartObjectSlotHandle slot, bool enabled) const noexcept {
        auto before = objects.SetSlotEnabled(slot, enabled);
        if (!before) {
            LogInteractionFailure(context, *this, "enable or disable a slot", before.Error());
        }

        return before;
    }

    bool enableSlot_;
    InteractionModifyTiming timing_;
    bool handleExternalStopAsFailure_;
};

class SendSlotEventRuntime final : public SlotChangeRuntime {
public:
    SendSlotEventRuntime(const tags::Tag& tag, InstancedStruct<> payload,
                         InteractionTriggerTiming timing, bool handleExternalStopAsFailure,
                         bool triggerOnReselect) noexcept
        : SlotChangeRuntime(IsInteractionExitTiming(timing)), tag_(tag), payload_(Move(payload)),
          timing_(timing), handleExternalStopAsFailure_(handleExternalStopAsFailure) {
        shouldStateChangeOnReselect_ = triggerOnReselect;
    }

    StateTreeRunStatus EnterState(StateTreeExecutionContext& context,
                                  const StateTreeTransitionResult&) const noexcept override {
        if (timing_ == InteractionTriggerTiming::OnEnter) {
            Send(context);
        }

        // 받을 자리가 없어도 이 상태가 할 일은 남는다(UE).
        return StateTreeRunStatus::Running;
    }

    void ExitState(StateTreeExecutionContext& context,
                   const StateTreeTransitionResult& transition) const noexcept override {
        if (RunsOnInteractionExit(timing_, transition, handleExternalStopAsFailure_)) {
            Send(context);
        }
    }

private:
    void Send(StateTreeExecutionContext& context) const noexcept {
        const SmartObjectSlotHandle slot =
            context.InstanceDataAs<SendSlotEventTaskInstanceData>(*this)->targetSlot;
        auto* const objects = OpenInteractionSlot(context, *this, slot);
        if (objects == nullptr) {
            return;
        }

        if (auto sent = objects->SendSlotEvent(slot, tag_, payload_); !sent) {
            LogInteractionFailure(context, *this, "send a slot event", sent.Error());
        }
    }

    tags::Tag tag_;
    InstancedStruct<> payload_;
    InteractionTriggerTiming timing_;
    bool handleExternalStopAsFailure_;
};

} // namespace

Result<UniquePtr<StateTreeRuntimeNode>>
ModifySlotTagTask::CreateRuntimeNode(StateTreeBuildContext& context) const noexcept {
    if (auto checked = CheckInteractionTag(context, tag, "tag"); !checked) {
        return Result<UniquePtr<StateTreeRuntimeNode>>::Failure(checked.Error());
    }

    return MakeInteractionNode<ModifySlotTagRuntime>(context, tag, operation, timing,
                                                     handleExternalStopAsFailure);
}

StateTreeInstanceDefaults ModifySlotTagTask::InstanceDefaults() const noexcept {
    return StateTreeInstanceDefaults::Of(instance);
}

Result<UniquePtr<StateTreeRuntimeNode>>
SetSlotEnabledTask::CreateRuntimeNode(StateTreeBuildContext& context) const noexcept {
    return MakeInteractionNode<SetSlotEnabledRuntime>(context, enableSlot, timing,
                                                      handleExternalStopAsFailure);
}

StateTreeInstanceDefaults SetSlotEnabledTask::InstanceDefaults() const noexcept {
    return StateTreeInstanceDefaults::Of(instance);
}

Result<UniquePtr<StateTreeRuntimeNode>>
SendSlotEventTask::CreateRuntimeNode(StateTreeBuildContext& context) const noexcept {
    using Created = Result<UniquePtr<StateTreeRuntimeNode>>;
    if (eventTag == tags::Tag{} && payload.IsEmpty()) {
        Log::Error(LogGameplayInteractions,
                   "State Tree ({Asset}) node ({Node}) needs an event tag or a payload",
                   context.TreeName(), context.NodeName());
        return Created::Failure(ErrorCode::InvalidArgument);
    }

    auto copy = payload.TryClone(context.NodeAllocator());
    if (!copy) {
        return Created::Failure(copy.Error());
    }

    return MakeInteractionNode<SendSlotEventRuntime>(context, eventTag, Move(copy.Value()), timing,
                                                     handleExternalStopAsFailure,
                                                     triggerOnReselect);
}

StateTreeInstanceDefaults SendSlotEventTask::InstanceDefaults() const noexcept {
    return StateTreeInstanceDefaults::Of(instance);
}

} // namespace rocks
