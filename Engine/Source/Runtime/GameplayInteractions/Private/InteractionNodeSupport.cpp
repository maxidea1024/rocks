#include "InteractionNodeSupport.h"

#include "GameplayInteractionsLog.h"

#include <GameplayInteractions/Conditions/InteractionCondition.h>
#include <GameplayInteractions/InteractionStateTreeSchema.generated.h>
#include <GameplayInteractions/InteractionStateTreeSchema.h>
#include <GameplayInteractions/Tasks/InteractionTask.h>
#include <StateTree/Execution/StateTreeExecutionContext.h>
#include <StateTree/StateTreeTemplate.h>
#include <World/World.h>

namespace rocks {

TypeId InteractionTask::RequiredSchema() const noexcept {
    return TypeIdOf<InteractionStateTreeSchema>();
}

TypeId InteractionCondition::RequiredSchema() const noexcept {
    return TypeIdOf<InteractionStateTreeSchema>();
}

SmartObjectSubsystem* InteractionObjects(const StateTreeExecutionContext& context) noexcept {
    return StateTreeWorldAccess::Of(context).GetWorld().GetSubsystem<SmartObjectSubsystem>();
}

SmartObjectSubsystem* OpenInteractionSlot(const StateTreeExecutionContext& context,
                                          const StateTreeRuntimeNode& node,
                                          SmartObjectSlotHandle slot) noexcept {
    if (!slot.IsSet()) {
        Log::Error(LogGameplayInteractions, "State Tree ({Asset}) node ({Node}) has no slot to use",
                   context.CurrentTemplate()->AssetName(), node.NodeName());
        return nullptr;
    }

    SmartObjectSubsystem* const objects = InteractionObjects(context);
    if (objects == nullptr || !objects->IsValid(slot)) {
        Log::Warning(LogGameplayInteractions,
                     "State Tree ({Asset}) node ({Node}) can't use its slot: the smart object is "
                     "gone",
                     context.CurrentTemplate()->AssetName(), node.NodeName());
        return nullptr;
    }

    return objects;
}

void LogInteractionFailure(const StateTreeExecutionContext& context,
                           const StateTreeRuntimeNode& node, StringView action,
                           ErrorCode error) noexcept {
    Log::Error(
        LogGameplayInteractions, "State Tree ({Asset}) node ({Node}) could not {Action}: {Error}",
        context.CurrentTemplate()->AssetName(), node.NodeName(), action, ErrorCodeName(error));
}

Result<void> CheckInteractionTag(const StateTreeBuildContext& context, const tags::Tag& tag,
                                 StringView member) noexcept {
    if (tag != tags::Tag{}) {
        return Result<void>::Success();
    }

    Log::Error(LogGameplayInteractions,
               "State Tree ({Asset}) node ({Node}) needs a tag in {Member}", context.TreeName(),
               context.NodeName(), member);
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

} // namespace rocks
