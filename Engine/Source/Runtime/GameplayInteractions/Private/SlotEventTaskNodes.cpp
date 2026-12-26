#include "InteractionNodeSupport.h"

#include <GameplayInteractions/Tasks/ListenSlotEventsTask.h>
#include <GameplayInteractions/Tasks/ListenSlotEventsTaskInstanceData.generated.h>
#include <GameplayInteractions/Tasks/SyncSlotTagStateTask.h>
#include <GameplayInteractions/Tasks/SyncSlotTagStateTaskInstanceData.generated.h>
#include <GameplayInteractions/Tasks/SyncSlotTagTransitionTask.h>
#include <GameplayInteractions/Tasks/SyncSlotTagTransitionTaskInstanceData.generated.h>
#include <SmartObjects/SmartObjectEvent.h>
#include <StateTree/Execution/StateTreeExecutionContext.h>
#include <StateTree/Execution/StateTreeWeakExecutionContext.h>
#include <StateTree/Runtime/StateTreeRuntimeTask.h>

// 자리의 event를 듣는 노드다(Docs/Design/SmartObject 6.5절).
namespace rocks {

namespace {

// 자리의 event를 듣는 task의 기반이다. Node는 파생 클래스이고
// OnSlotEvent(StateTreeExecutionContext&, Data&, const SmartObjectEvent&)를 가진다. Data에는
// targetSlot, listenedSlot, subscription이 있다.
template <class Node, class Data>
class SlotEventRuntime : public StateTreeRuntimeTask {
public:
    void ExitState(StateTreeExecutionContext& context,
                   const StateTreeTransitionResult&) const noexcept override {
        StopListening(context, *context.InstanceDataAs<Data>(*this));
    }

protected:
    SlotEventRuntime() noexcept {
        shouldCallTick_ = false;
        shouldCopyBoundPropertiesOnTick_ = false;
        shouldCopyBoundPropertiesOnExitState_ = false;
    }

    // data.targetSlot을 듣는다. 실패하면 알린 뒤 거짓이다.
    bool Listen(StateTreeExecutionContext& context, SmartObjectSubsystem& objects,
                Data& data) const noexcept {
        const auto subscribed = objects.Subscribe(
            data.targetSlot.object,
            SmartObjectSubsystem::EventDelegate::CreateLambda(
                [weak =
                     context.MakeWeakExecutionContext()](const SmartObjectEvent& event) noexcept {
                    static_cast<void>(weak.Run([&](StateTreeExecutionContext& now) noexcept {
                        const auto& node = *static_cast<const Node*>(now.CurrentNode());
                        Data* const current = now.InstanceDataAs<Data>(node);
                        if (current != nullptr && current->listenedSlot == event.slot) {
                            node.OnSlotEvent(now, *current, event);
                        }
                    }));
                }));
        if (!subscribed) {
            LogInteractionFailure(context, *this, "listen to a slot", subscribed.Error());
            return false;
        }

        data.listenedSlot = data.targetSlot;
        data.subscription = subscribed.Value();
        return true;
    }

    static void StopListening(StateTreeExecutionContext& context, Data& data) noexcept {
        auto* const objects = InteractionObjects(context);
        if (data.subscription.IsValid() && objects != nullptr) {
            // 객체가 없어졌으면 구독도 이미 없다.
            (void)objects->Unsubscribe(data.listenedSlot.object, data.subscription);
        }

        data.subscription.Reset();
        data.listenedSlot = SmartObjectSlotHandle{};
    }
};

class ListenSlotEventsRuntime final
    : public SlotEventRuntime<ListenSlotEventsRuntime, ListenSlotEventsTaskInstanceData> {
public:
    StateTreeRunStatus EnterState(StateTreeExecutionContext& context,
                                  const StateTreeTransitionResult&) const noexcept override {
        auto& data = *context.InstanceDataAs<ListenSlotEventsTaskInstanceData>(*this);
        auto* const objects = OpenInteractionSlot(context, *this, data.targetSlot);
        return objects != nullptr && Listen(context, *objects, data) ? StateTreeRunStatus::Running
                                                                     : StateTreeRunStatus::Failed;
    }

    void OnSlotEvent(StateTreeExecutionContext& context, ListenSlotEventsTaskInstanceData&,
                     const SmartObjectEvent& event) const noexcept {
        if (event.reason != SmartObjectChangeReason::Event) {
            return;
        }

        InstancedStruct<> payload;
        if (event.payload != nullptr) {
            auto copy = event.payload->TryClone(context.InstanceAllocator());
            if (!copy) {
                LogInteractionFailure(context, *this, "copy an event payload", copy.Error());
                return;
            }

            payload = Move(copy.Value());
        }

        static_cast<void>(context.SendEvent(event.tag, Move(payload)));
    }
};

class SyncSlotTagStateRuntime final
    : public SlotEventRuntime<SyncSlotTagStateRuntime, SyncSlotTagStateTaskInstanceData> {
public:
    SyncSlotTagStateRuntime(const tags::Tag& tagToMonitor, const tags::Tag& breakEventTag) noexcept
        : tagToMonitor_(tagToMonitor), breakEventTag_(breakEventTag) {
    }

    StateTreeRunStatus EnterState(StateTreeExecutionContext& context,
                                  const StateTreeTransitionResult&) const noexcept override {
        auto& data = *context.InstanceDataAs<SyncSlotTagStateTaskInstanceData>(*this);
        data.breakSignalled = false;
        auto* const objects = OpenInteractionSlot(context, *this, data.targetSlot);
        if (objects == nullptr) {
            return StateTreeRunStatus::Failed;
        }

        if (!objects->HasSlotTag(data.targetSlot, tagToMonitor_)) {
            SignalBreak(context, data);
            return StateTreeRunStatus::Running;
        }

        return Listen(context, *objects, data) ? StateTreeRunStatus::Running
                                               : StateTreeRunStatus::Failed;
    }

    void ExitState(StateTreeExecutionContext& context,
                   const StateTreeTransitionResult&) const noexcept override {
        auto& data = *context.InstanceDataAs<SyncSlotTagStateTaskInstanceData>(*this);
        StopListening(context, data);
        SignalBreak(context, data);
    }

    void OnSlotEvent(StateTreeExecutionContext& context, SyncSlotTagStateTaskInstanceData& data,
                     const SmartObjectEvent& event) const noexcept {
        const auto* const objects = InteractionObjects(context);
        if (event.reason == SmartObjectChangeReason::TagRemoved && objects != nullptr &&
            !objects->HasSlotTag(data.listenedSlot, tagToMonitor_)) {
            SignalBreak(context, data);
        }
    }

private:
    // 자리와 이 tree 양쪽에 한 번만 알린다.
    void SignalBreak(StateTreeExecutionContext& context,
                     SyncSlotTagStateTaskInstanceData& data) const noexcept {
        if (data.breakSignalled) {
            return;
        }

        // 보내는 동안 다시 불릴 수 있다.
        data.breakSignalled = true;
        if (auto* const objects = InteractionObjects(context)) {
            // 객체가 없어졌으면 받을 쪽도 없다.
            (void)objects->SendSlotEvent(data.targetSlot, breakEventTag_, {});
        }

        static_cast<void>(context.SendEvent(breakEventTag_));
    }

    tags::Tag tagToMonitor_;
    tags::Tag breakEventTag_;
};

class SyncSlotTagTransitionRuntime final
    : public SlotEventRuntime<SyncSlotTagTransitionRuntime, SyncSlotTagTransitionTaskInstanceData> {
public:
    SyncSlotTagTransitionRuntime(const tags::Tag& fromTag, const tags::Tag& toTag,
                                 const tags::Tag& eventTag) noexcept
        : fromTag_(fromTag), toTag_(toTag), eventTag_(eventTag) {
    }

    StateTreeRunStatus EnterState(StateTreeExecutionContext& context,
                                  const StateTreeTransitionResult&) const noexcept override {
        auto& data = *context.InstanceDataAs<SyncSlotTagTransitionTaskInstanceData>(*this);
        data.phase = InteractionSyncPhase::WaitingForFrom;
        auto* const objects = OpenInteractionSlot(context, *this, data.targetSlot);
        if (objects == nullptr) {
            return StateTreeRunStatus::Failed;
        }

        // 상대가 이미 넘어갔으면 기다릴 것이 없다.
        if (objects->HasSlotTag(data.targetSlot, toTag_)) {
            Complete(context, data);
            return StateTreeRunStatus::Running;
        }

        // 상대를 넘기는 event의 답으로 태그가 바로 붙을 수 있으므로 먼저 듣는다.
        if (!Listen(context, *objects, data)) {
            return StateTreeRunStatus::Failed;
        }

        Advance(context, *objects, data);
        return StateTreeRunStatus::Running;
    }

    void OnSlotEvent(StateTreeExecutionContext& context,
                     SyncSlotTagTransitionTaskInstanceData& data,
                     const SmartObjectEvent& event) const noexcept {
        auto* const objects = InteractionObjects(context);
        if (event.reason == SmartObjectChangeReason::TagAdded && objects != nullptr) {
            Advance(context, *objects, data);
        }
    }

private:
    void Advance(StateTreeExecutionContext& context, SmartObjectSubsystem& objects,
                 SyncSlotTagTransitionTaskInstanceData& data) const noexcept {
        const SmartObjectSlotHandle slot = data.listenedSlot;
        if (data.phase == InteractionSyncPhase::WaitingForFrom &&
            objects.HasSlotTag(slot, fromTag_)) {
            // 보내는 동안 다시 불릴 수 있다.
            data.phase = InteractionSyncPhase::WaitingForTo;
            if (auto sent = objects.SendSlotEvent(slot, eventTag_, {}); !sent) {
                LogInteractionFailure(context, *this, "send a slot event", sent.Error());
            }
        }

        if (data.phase == InteractionSyncPhase::WaitingForTo && objects.HasSlotTag(slot, toTag_)) {
            Complete(context, data);
        }
    }

    void Complete(StateTreeExecutionContext& context,
                  SyncSlotTagTransitionTaskInstanceData& data) const noexcept {
        data.phase = InteractionSyncPhase::Completed;
        static_cast<void>(context.SendEvent(eventTag_));
    }

    tags::Tag fromTag_;
    tags::Tag toTag_;
    tags::Tag eventTag_;
};

} // namespace

Result<UniquePtr<StateTreeRuntimeNode>>
ListenSlotEventsTask::CreateRuntimeNode(StateTreeBuildContext& context) const noexcept {
    return MakeInteractionNode<ListenSlotEventsRuntime>(context);
}

StateTreeInstanceDefaults ListenSlotEventsTask::InstanceDefaults() const noexcept {
    return StateTreeInstanceDefaults::Of(instance);
}

Result<UniquePtr<StateTreeRuntimeNode>>
SyncSlotTagStateTask::CreateRuntimeNode(StateTreeBuildContext& context) const noexcept {
    // 비운 태그를 한 번에 모두 알린다.
    const bool monitored = CheckInteractionTag(context, tagToMonitor, "tagToMonitor").IsOk();
    const bool breaks = CheckInteractionTag(context, breakEventTag, "breakEventTag").IsOk();
    if (!monitored || !breaks) {
        return Result<UniquePtr<StateTreeRuntimeNode>>::Failure(ErrorCode::InvalidArgument);
    }

    return MakeInteractionNode<SyncSlotTagStateRuntime>(context, tagToMonitor, breakEventTag);
}

StateTreeInstanceDefaults SyncSlotTagStateTask::InstanceDefaults() const noexcept {
    return StateTreeInstanceDefaults::Of(instance);
}

Result<UniquePtr<StateTreeRuntimeNode>>
SyncSlotTagTransitionTask::CreateRuntimeNode(StateTreeBuildContext& context) const noexcept {
    // 비운 태그를 한 번에 모두 알린다.
    const bool from = CheckInteractionTag(context, transitionFromTag, "transitionFromTag").IsOk();
    const bool to = CheckInteractionTag(context, transitionToTag, "transitionToTag").IsOk();
    const bool event =
        CheckInteractionTag(context, transitionEventTag, "transitionEventTag").IsOk();
    if (!from || !to || !event) {
        return Result<UniquePtr<StateTreeRuntimeNode>>::Failure(ErrorCode::InvalidArgument);
    }

    return MakeInteractionNode<SyncSlotTagTransitionRuntime>(context, transitionFromTag,
                                                             transitionToTag, transitionEventTag);
}

StateTreeInstanceDefaults SyncSlotTagTransitionTask::InstanceDefaults() const noexcept {
    return StateTreeInstanceDefaults::Of(instance);
}

} // namespace rocks
