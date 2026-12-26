#include "GameplayInteractionsLog.h"
#include "InteractionNodeSupport.h"

#include <GameplayInteractions/Conditions/IsSlotHandleValidCondition.h>
#include <GameplayInteractions/Conditions/IsSlotHandleValidConditionInstanceData.generated.h>
#include <GameplayInteractions/Conditions/SlotTagQueryCondition.h>
#include <GameplayInteractions/Conditions/SlotTagQueryConditionInstanceData.generated.h>
#include <GameplayInteractions/Conditions/SlotTagsMatchCondition.h>
#include <GameplayInteractions/Conditions/SlotTagsMatchConditionInstanceData.generated.h>
#include <StateTree/Execution/StateTreeExecutionContext.h>
#include <StateTree/Runtime/StateTreeRuntimeCondition.h>
#include <Tags/TagDictionary.h>
#include <Tags/TagIdSet.h>
#include <Tags/TagValues.h>

// 자리를 보는 condition 노드다(Docs/Design/SmartObject 6.5절).
namespace rocks {

namespace {

// slot의 태그로 matches(tags) -> bool을 부른 답이다. 없어진 자리면 거짓이다.
template <class Matches>
bool TestSlotTags(const SmartObjectSubsystem& objects, SmartObjectSlotHandle slot,
                  InteractionSlotTagSource source, bool invert, Matches&& matches) noexcept {
    if (!objects.IsValid(slot)) {
        return false;
    }

    if (source == InteractionSlotTagSource::ActivityTags) {
        const auto definition = objects.Definition(slot.object);
        return matches(definition->Slots()[slot.slot].ownActivityTags) != invert;
    }

    bool result = false;
    const auto read = objects.ReadSlotTags(
        slot, [&](const tags::TagIdSet& owned) noexcept { result = matches(owned) != invert; });
    return read.IsOk() && result;
}

class SlotTagsMatchRuntime final : public StateTreeRuntimeCondition {
public:
    SlotTagsMatchRuntime(InteractionSlotTagSource source, bool all, bool exact,
                         bool invert) noexcept
        : source_(source), all_(all), exact_(exact), invert_(invert) {
    }

    bool TestCondition(StateTreeExecutionContext& context) const noexcept override {
        const auto& data = *context.InstanceDataAs<SlotTagsMatchConditionInstanceData>(*this);
        const auto* const objects = InteractionObjects(context);
        return objects != nullptr &&
               TestSlotTags(*objects, data.slot, source_, invert_,
                            [&](const tags::TagIdSet& owned) noexcept {
                                return Matches(objects->Dictionary(), owned, data.tagsToMatch);
                            });
    }

private:
    bool Matches(const tags::TagDictionary& dictionary, const tags::TagIdSet& owned,
                 const tags::TagSet& wanted) const noexcept {
        for (const tags::Tag& tag : wanted.tags) {
            const tags::TagId id = tags::Resolve(dictionary, tag);
            const bool has = exact_ ? owned.HasExact(id) : owned.Has(id);
            if (has != all_) {
                return has;
            }
        }

        // 빈 목록이면 Any는 거짓, All은 참이다.
        return all_;
    }

    InteractionSlotTagSource source_;
    bool all_;
    bool exact_;
    bool invert_;
};

class SlotTagQueryRuntime final : public StateTreeRuntimeCondition {
public:
    SlotTagQueryRuntime(InteractionSlotTagSource source, tags::TagQuery query, bool invert) noexcept
        : source_(source), query_(Move(query)), invert_(invert) {
    }

    bool TestCondition(StateTreeExecutionContext& context) const noexcept override {
        const auto& data = *context.InstanceDataAs<SlotTagQueryConditionInstanceData>(*this);
        const auto* const objects = InteractionObjects(context);
        return objects != nullptr && TestSlotTags(*objects, data.slot, source_, invert_,
                                                  [&](const tags::TagIdSet& owned) noexcept {
                                                      return tags::MatchesQuery(query_, owned);
                                                  });
    }

private:
    InteractionSlotTagSource source_;
    tags::TagQuery query_;
    bool invert_;
};

class IsSlotHandleValidRuntime final : public StateTreeRuntimeCondition {
public:
    explicit IsSlotHandleValidRuntime(bool invert) noexcept : invert_(invert) {
    }

    bool TestCondition(StateTreeExecutionContext& context) const noexcept override {
        const auto& data = *context.InstanceDataAs<IsSlotHandleValidConditionInstanceData>(*this);
        const auto* const objects = InteractionObjects(context);
        return (objects != nullptr && objects->IsValid(data.slot)) != invert_;
    }

private:
    bool invert_;
};

} // namespace

Result<UniquePtr<StateTreeRuntimeNode>>
SlotTagsMatchCondition::CreateRuntimeNode(StateTreeBuildContext& context) const noexcept {
    if (matchType != tags::TagMatchType::Any && matchType != tags::TagMatchType::All) {
        Log::Error(LogGameplayInteractions,
                   "State Tree ({Asset}) node ({Node}) has an unknown tag match type",
                   context.TreeName(), context.NodeName());
        return Result<UniquePtr<StateTreeRuntimeNode>>::Failure(ErrorCode::InvalidArgument);
    }

    return MakeInteractionNode<SlotTagsMatchRuntime>(
        context, source, matchType == tags::TagMatchType::All, exactMatch, invert);
}

StateTreeInstanceDefaults SlotTagsMatchCondition::InstanceDefaults() const noexcept {
    return StateTreeInstanceDefaults::Of(instance);
}

Result<UniquePtr<StateTreeRuntimeNode>>
SlotTagQueryCondition::CreateRuntimeNode(StateTreeBuildContext& context) const noexcept {
    if (!tags::IsWellFormed(query)) {
        Log::Error(LogGameplayInteractions,
                   "State Tree ({Asset}) node ({Node}) has a broken tag query", context.TreeName(),
                   context.NodeName());
        return Result<UniquePtr<StateTreeRuntimeNode>>::Failure(ErrorCode::InvalidArgument);
    }

    tags::TagQuery copy(context.NodeAllocator());
    auto copied = copy.expressions.TryAppend(query.expressions.View());
    if (copied) {
        copied = copy.tags.TryAppend(query.tags.View());
    }

    if (!copied) {
        return Result<UniquePtr<StateTreeRuntimeNode>>::Failure(copied.Error());
    }

    return MakeInteractionNode<SlotTagQueryRuntime>(context, source, Move(copy), invert);
}

StateTreeInstanceDefaults SlotTagQueryCondition::InstanceDefaults() const noexcept {
    return StateTreeInstanceDefaults::Of(instance);
}

Result<UniquePtr<StateTreeRuntimeNode>>
IsSlotHandleValidCondition::CreateRuntimeNode(StateTreeBuildContext& context) const noexcept {
    return MakeInteractionNode<IsSlotHandleValidRuntime>(context, invert);
}

StateTreeInstanceDefaults IsSlotHandleValidCondition::InstanceDefaults() const noexcept {
    return StateTreeInstanceDefaults::Of(instance);
}

} // namespace rocks
