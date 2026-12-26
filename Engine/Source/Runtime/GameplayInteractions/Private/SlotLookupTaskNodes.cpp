#include "GameplayInteractionsLog.h"
#include "InteractionNodeSupport.h"

#include <GameplayInteractions/InteractionSlotUser.generated.h>
#include <GameplayInteractions/InteractionSlotUser.h>
#include <GameplayInteractions/Tasks/FindSlotEntranceTask.h>
#include <GameplayInteractions/Tasks/FindSlotEntranceTaskInstanceData.generated.h>
#include <GameplayInteractions/Tasks/FindSlotTask.h>
#include <GameplayInteractions/Tasks/FindSlotTaskInstanceData.generated.h>
#include <GameplayInteractions/Tasks/GetSlotActorTask.h>
#include <GameplayInteractions/Tasks/GetSlotActorTaskInstanceData.generated.h>
#include <GameplayInteractions/Tasks/GetSlotEntranceTagsTask.h>
#include <GameplayInteractions/Tasks/GetSlotEntranceTagsTaskInstanceData.generated.h>
#include <SmartObjects/SmartObjectSlotEntrance.h>
#include <StateTree/Execution/StateTreeExecutionContext.h>
#include <StateTree/Runtime/StateTreeRuntimeTask.h>
#include <StateTree/StateTreeTemplate.h>
#include <Tags/TagDictionary.h>
#include <Tags/TagValues.h>

// 자리와 입구를 찾거나 읽는 노드다(Docs/Design/SmartObject 6.5절).
namespace rocks {

namespace {

// 들어갈 때 한 번 일하는 task의 기반이다.
class SlotLookupRuntime : public StateTreeRuntimeTask {
protected:
    SlotLookupRuntime() noexcept {
        shouldCallTick_ = false;
        shouldCopyBoundPropertiesOnTick_ = false;
        shouldCopyBoundPropertiesOnExitState_ = false;
    }
};

Result<void> CopyTagSet(const tags::TagSet& source, tags::TagSet& target) noexcept {
    target.tags.Clear();
    return target.tags.TryAppend(source.tags.View());
}

// 기준 자리의 연결 가운데 태그가 tag이거나 그 하위인 첫 것의 자리다. 없으면 IndexNone이다.
usize FindLinkedSlot(const SmartObjectTemplate::Slot& reference, tags::TagId tag,
                     const tags::TagDictionary& dictionary) noexcept {
    for (const SmartObjectTemplate::Link& link : reference.links) {
        if (dictionary.Matches(link.tag, tag)) {
            return link.slot;
        }
    }

    return IndexNone;
}

// 자기 활동 태그에 tag이거나 그 하위가 있는 첫 자리다. 없으면 IndexNone이다.
usize FindActivitySlot(Span<const SmartObjectTemplate::Slot> slots, tags::TagId tag) noexcept {
    for (usize index = 0; index < slots.Size(); ++index) {
        if (slots[index].ownActivityTags.Has(tag)) {
            return index;
        }
    }

    return IndexNone;
}

class FindSlotRuntime final : public SlotLookupRuntime {
public:
    FindSlotRuntime(InteractionSlotLookup lookup, const tags::Tag& tag) noexcept
        : tag_(tag), lookup_(lookup) {
    }

    StateTreeRunStatus EnterState(StateTreeExecutionContext& context,
                                  const StateTreeTransitionResult&) const noexcept override {
        auto& data = *context.InstanceDataAs<FindSlotTaskInstanceData>(*this);
        data.resultSlot = SmartObjectSlotHandle{};
        const auto* const objects = OpenInteractionSlot(context, *this, data.referenceSlot);
        if (objects == nullptr) {
            return StateTreeRunStatus::Failed;
        }

        const auto definition = objects->Definition(data.referenceSlot.object);
        const tags::TagDictionary& dictionary = objects->Dictionary();
        const tags::TagId tag = tags::Resolve(dictionary, tag_);
        const auto slots = definition->Slots();
        const usize found = lookup_ == InteractionSlotLookup::LinkTag
                                ? FindLinkedSlot(slots[data.referenceSlot.slot], tag, dictionary)
                                : FindActivitySlot(slots, tag);
        if (found == IndexNone) {
            return StateTreeRunStatus::Failed;
        }

        data.resultSlot.object = data.referenceSlot.object;
        data.resultSlot.slot = static_cast<uint16>(found);
        return StateTreeRunStatus::Running;
    }

private:
    tags::Tag tag_;
    InteractionSlotLookup lookup_;
};

class FindSlotEntranceRuntime final : public SlotLookupRuntime {
public:
    explicit FindSlotEntranceRuntime(const SmartObjectEntranceRequest& request) noexcept
        : request_(request) {
    }

    StateTreeRunStatus EnterState(StateTreeExecutionContext& context,
                                  const StateTreeTransitionResult&) const noexcept override {
        auto& data = *context.InstanceDataAs<FindSlotEntranceTaskInstanceData>(*this);
        data.entranceTransform = Transform{};
        data.entranceTags.tags.Clear();
        data.entranceHandle = SmartObjectEntranceHandle{};
        auto* const objects = OpenInteractionSlot(context, *this, data.referenceSlot);
        if (objects == nullptr) {
            return StateTreeRunStatus::Failed;
        }

        const StateTreeWorldAccess& access = StateTreeWorldAccess::Of(context);
        SmartObjectEntranceRequest request = request_;
        request.user = data.actor.Handle();
        if (!access.IsValid(request.user)) {
            Log::Error(LogGameplayInteractions,
                       "State Tree ({Asset}) node ({Node}) has no actor to find an entrance for",
                       context.CurrentTemplate()->AssetName(), NodeName());
            return StateTreeRunStatus::Failed;
        }

        request.searchLocation = access.ActorLocation(request.user);
        const auto found = objects->FindEntrance(data.referenceSlot, request);
        if (!found) {
            // 쓸 수 있는 입구가 없는 것은 오류가 아니다. tree가 실패 전환으로 다룬다.
            if (found.Error() != ErrorCode::NotFound) {
                LogInteractionFailure(context, *this, "find a slot entrance", found.Error());
            }

            return StateTreeRunStatus::Failed;
        }

        const SmartObjectEntranceResult& entrance = found.Value();
        if (auto copied = CopyTagSet(entrance.tags, data.entranceTags); !copied) {
            LogInteractionFailure(context, *this, "copy the entrance tags", copied.Error());
            return StateTreeRunStatus::Failed;
        }

        data.entranceTransform = Transform(entrance.rotation.ToQuaternion(),
                                           entrance.location.location, Vec3d(1.0, 1.0, 1.0));
        data.entranceHandle = entrance.entrance;
        return StateTreeRunStatus::Running;
    }

private:
    // 사용자와 찾는 위치는 들어갈 때 채운다.
    SmartObjectEntranceRequest request_;
};

class GetSlotEntranceTagsRuntime final : public SlotLookupRuntime {
public:
    StateTreeRunStatus EnterState(StateTreeExecutionContext& context,
                                  const StateTreeTransitionResult&) const noexcept override {
        auto& data = *context.InstanceDataAs<GetSlotEntranceTagsTaskInstanceData>(*this);
        data.entranceTags.tags.Clear();
        const SmartObjectSlotHandle slot = data.entrance.slot;
        const auto* const objects = OpenInteractionSlot(context, *this, slot);
        if (objects == nullptr) {
            return StateTreeRunStatus::Failed;
        }

        if (data.entrance.IsSlotItself()) {
            return StateTreeRunStatus::Running;
        }

        const auto definition = objects->Definition(slot.object);
        const auto& entrances = definition->Slots()[slot.slot].entrances;
        if (data.entrance.entrance >= entrances.Size()) {
            LogInteractionFailure(context, *this, "read the entrance tags",
                                  ErrorCode::InvalidArgument);
            return StateTreeRunStatus::Failed;
        }

        if (auto copied = CopyTagSet(entrances[data.entrance.entrance]->tags, data.entranceTags);
            !copied) {
            LogInteractionFailure(context, *this, "copy the entrance tags", copied.Error());
            return StateTreeRunStatus::Failed;
        }

        return StateTreeRunStatus::Running;
    }
};

class GetSlotActorRuntime final : public SlotLookupRuntime {
public:
    explicit GetSlotActorRuntime(bool failIfNotFound) noexcept : failIfNotFound_(failIfNotFound) {
    }

    StateTreeRunStatus EnterState(StateTreeExecutionContext& context,
                                  const StateTreeTransitionResult&) const noexcept override {
        auto& data = *context.InstanceDataAs<GetSlotActorTaskInstanceData>(*this);
        data.resultActor = WeakObjectRef<Actor>{};
        const auto* const objects = OpenInteractionSlot(context, *this, data.targetSlot);
        if (objects == nullptr) {
            return StateTreeRunStatus::Failed;
        }

        // 아직 상호작용하지 않는 자리면 값이 없다.
        (void)objects->ReadSlotData<InteractionSlotUser>(
            data.targetSlot,
            [&](const InteractionSlotUser& user) noexcept { data.resultActor = user.actor; });
        if (StateTreeWorldAccess::Of(context).IsValid(data.resultActor.Handle())) {
            return StateTreeRunStatus::Running;
        }

        data.resultActor = WeakObjectRef<Actor>{};
        return failIfNotFound_ ? StateTreeRunStatus::Failed : StateTreeRunStatus::Running;
    }

private:
    bool failIfNotFound_;
};

} // namespace

Result<UniquePtr<StateTreeRuntimeNode>>
FindSlotTask::CreateRuntimeNode(StateTreeBuildContext& context) const noexcept {
    if (auto checked = CheckInteractionTag(context, tag, "tag"); !checked) {
        return Result<UniquePtr<StateTreeRuntimeNode>>::Failure(checked.Error());
    }

    return MakeInteractionNode<FindSlotRuntime>(context, lookup, tag);
}

StateTreeInstanceDefaults FindSlotTask::InstanceDefaults() const noexcept {
    return StateTreeInstanceDefaults::Of(instance);
}

Result<UniquePtr<StateTreeRuntimeNode>>
FindSlotEntranceTask::CreateRuntimeNode(StateTreeBuildContext& context) const noexcept {
    SmartObjectEntranceRequest request;
    request.locationType = locationType;
    request.selection = selection;
    request.projectNavigation = projectNavigation;
    request.traceGround = traceGround;
    request.checkTransition = checkTransition;
    request.checkEntranceOverlap = checkEntranceOverlap;
    request.checkSlotOverlap = checkSlotOverlap;
    request.keepUpright = keepUpright;
    request.useSlotLocationAsFallback = useSlotLocationAsFallback;
    request.validationFilter = validationFilter;
    return MakeInteractionNode<FindSlotEntranceRuntime>(context, request);
}

StateTreeInstanceDefaults FindSlotEntranceTask::InstanceDefaults() const noexcept {
    return StateTreeInstanceDefaults::Of(instance);
}

Result<UniquePtr<StateTreeRuntimeNode>>
GetSlotEntranceTagsTask::CreateRuntimeNode(StateTreeBuildContext& context) const noexcept {
    return MakeInteractionNode<GetSlotEntranceTagsRuntime>(context);
}

StateTreeInstanceDefaults GetSlotEntranceTagsTask::InstanceDefaults() const noexcept {
    return StateTreeInstanceDefaults::Of(instance);
}

Result<UniquePtr<StateTreeRuntimeNode>>
GetSlotActorTask::CreateRuntimeNode(StateTreeBuildContext& context) const noexcept {
    return MakeInteractionNode<GetSlotActorRuntime>(context, failIfNotFound);
}

StateTreeInstanceDefaults GetSlotActorTask::InstanceDefaults() const noexcept {
    return StateTreeInstanceDefaults::Of(instance);
}

} // namespace rocks
