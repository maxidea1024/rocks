#include "../StateTreeLog.h"
#include "StateTreeValueCondition.h"

#include <Core/Move.h>
#include <StateTree/Conditions/StateTreeTagMatchCondition.h>
#include <StateTree/Conditions/StateTreeTagMatchConditionInstanceData.generated.h>
#include <StateTree/Conditions/StateTreeTagQueryCondition.h>
#include <StateTree/Conditions/StateTreeTagQueryConditionInstanceData.generated.h>
#include <StateTree/Conditions/StateTreeTagSetMatchCondition.h>
#include <StateTree/Conditions/StateTreeTagSetMatchConditionInstanceData.generated.h>
#include <StateTree/Conditions/StateTreeTagSingleMatchCondition.h>
#include <StateTree/Conditions/StateTreeTagSingleMatchConditionInstanceData.generated.h>
#include <Tags/TagDictionary.h>
#include <Tags/TagQuery.h>
#include <Tags/TagValues.h>

// 태그 condition이다(UE StateTreeGameplayTagConditions.cpp — Docs/Design/StateTree 11.10절).
namespace rocks {

Result<UniquePtr<StateTreeRuntimeNode>>
StateTreeTagSingleMatchCondition::CreateRuntimeNode(StateTreeBuildContext& context) const noexcept {
    context.RequireTagDictionary();
    return MakeStateTreeValueCondition<StateTreeTagSingleMatchConditionInstanceData>(
        context, [exact = exactMatch,
                  inverted = invert](const StateTreeTagSingleMatchConditionInstanceData& data,
                                     StateTreeExecutionContext& execution) noexcept {
            const tags::TagDictionary& tags = *execution.Tags();
            const tags::TagId left = tags::Resolve(tags, data.left);
            const tags::TagId right = tags::Resolve(tags, data.right);
            return (exact ? tags.MatchesExact(left, right) : tags.Matches(left, right)) != inverted;
        });
}

Result<UniquePtr<StateTreeRuntimeNode>>
StateTreeTagMatchCondition::CreateRuntimeNode(StateTreeBuildContext& context) const noexcept {
    context.RequireTagDictionary();
    return MakeStateTreeValueCondition<StateTreeTagMatchConditionInstanceData>(
        context,
        [exact = exactMatch, inverted = invert](const StateTreeTagMatchConditionInstanceData& data,
                                                StateTreeExecutionContext& execution) noexcept {
            const tags::TagDictionary& tags = *execution.Tags();
            const tags::TagId tag = tags::Resolve(tags, data.tag);
            const bool has = exact ? tags::HasTagExact(tags, data.tags, tag)
                                   : tags::HasTag(tags, data.tags, tag);
            return has != inverted;
        });
}

Result<UniquePtr<StateTreeRuntimeNode>>
StateTreeTagSetMatchCondition::CreateRuntimeNode(StateTreeBuildContext& context) const noexcept {
    if (matchType != tags::TagMatchType::Any && matchType != tags::TagMatchType::All) {
        Log::Error(LogStateTree, "State Tree ({Asset}) node ({Node}) has an unknown tag match type",
                   context.TreeName(), context.NodeName());
        return Result<UniquePtr<StateTreeRuntimeNode>>::Failure(ErrorCode::InvalidArgument);
    }

    context.RequireTagDictionary();
    return MakeStateTreeValueCondition<StateTreeTagSetMatchConditionInstanceData>(
        context, [all = matchType == tags::TagMatchType::All, exact = exactMatch,
                  inverted = invert](const StateTreeTagSetMatchConditionInstanceData& data,
                                     StateTreeExecutionContext& execution) noexcept {
            const tags::TagDictionary& tags = *execution.Tags();
            const bool has = all ? tags::HasAllTags(tags, data.tags, data.otherTags, exact)
                                 : tags::HasAnyTag(tags, data.tags, data.otherTags, exact);
            return has != inverted;
        });
}

Result<UniquePtr<StateTreeRuntimeNode>>
StateTreeTagQueryCondition::CreateRuntimeNode(StateTreeBuildContext& context) const noexcept {
    if (!tags::IsWellFormed(query)) {
        Log::Error(LogStateTree, "State Tree ({Asset}) node ({Node}) has a broken tag query",
                   context.TreeName(), context.NodeName());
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

    context.RequireTagDictionary();
    return MakeStateTreeValueCondition<StateTreeTagQueryConditionInstanceData>(
        context,
        [wanted = Move(copy), inverted = invert](const StateTreeTagQueryConditionInstanceData& data,
                                                 StateTreeExecutionContext& execution) noexcept {
            return tags::MatchesQuery(*execution.Tags(), wanted, data.tags) != inverted;
        });
}

StateTreeInstanceDefaults StateTreeTagSingleMatchCondition::InstanceDefaults() const noexcept {
    return StateTreeInstanceDefaults::Of(instance);
}

StateTreeInstanceDefaults StateTreeTagMatchCondition::InstanceDefaults() const noexcept {
    return StateTreeInstanceDefaults::Of(instance);
}

StateTreeInstanceDefaults StateTreeTagSetMatchCondition::InstanceDefaults() const noexcept {
    return StateTreeInstanceDefaults::Of(instance);
}

StateTreeInstanceDefaults StateTreeTagQueryCondition::InstanceDefaults() const noexcept {
    return StateTreeInstanceDefaults::Of(instance);
}

} // namespace rocks
