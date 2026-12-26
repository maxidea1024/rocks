#include "GameplayInteractionsLog.h"

#include <Core/Move.h>
#include <GameplayInteractions/InteractionStateTreeSchema.generated.h>
#include <GameplayInteractions/InteractionStateTreeSchema.h>
#include <GameplayInteractions/StateTreeInteractionBehavior.h>
#include <GameplayInteractions/StateTreeInteractionRuntime.h>
#include <GameplayStateTree/StateTreeTemplateSet.h>
#include <Object/ObjectRegistry.h>
#include <SmartObjects/SmartObjectBuildContext.h>
#include <StateTree/StateTreeGlobalParameters.h>

// 자리에서 StateTree를 돌리는 행동의 정의다(UE GameplayInteractionSmartObjectBehaviorDefinition.cpp
// — Docs/Design/SmartObject 6.1절).
namespace rocks {

StateTreeInteractionRuntime::~StateTreeInteractionRuntime() noexcept = default;

Result<UniquePtr<SmartObjectRuntimeBehavior>> StateTreeInteractionBehavior::CreateRuntimeBehavior(
    SmartObjectBuildContext& context) const noexcept {
    using Created = Result<UniquePtr<SmartObjectRuntimeBehavior>>;
    if (stateTree.asset.Handle().IsNull()) {
        Log::Error(LogGameplayInteractions,
                   "Smart object ({Definition}) has an interaction without a State Tree",
                   context.DefinitionName());
        return Created::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = context.BehaviorAllocator();
    Array<SharedPtr<const StateTreeTemplate>> templates(allocator);
    if (auto built = BuildStateTreeTemplates(context.Assets(), context.Access(),
                                             stateTree.asset.Handle(), allocator, templates);
        !built) {
        Log::Error(LogGameplayInteractions,
                   "Smart object ({Definition}) can't build the State Tree of its interaction: "
                   "{Error}",
                   context.DefinitionName(), ErrorCodeName(built.Error()));
        return Created::Failure(built.Error());
    }

    const StateTreeTemplate& tree = *templates[0];
    const auto schema = context.Assets().AcquireRegisteredType(context.Access(), tree.SchemaType());
    if (!schema || !schema.Value().IsA(TypeIdOf<InteractionStateTreeSchema>())) {
        Log::Error(LogGameplayInteractions,
                   "Smart object ({Definition}) can't run State Tree ({StateTree}) because its "
                   "schema is not an interaction schema",
                   context.DefinitionName(), tree.AssetName());
        return Created::Failure(ErrorCode::InvalidArgument);
    }

    auto parameters =
        MakeStateTreeGlobalParameters(context.Assets().Types(), tree, stateTree.parameters,
                                      stateTree.parameterOverrides.View(), allocator);
    if (!parameters) {
        return Created::Failure(parameters.Error());
    }

    return context.MakeBehavior<StateTreeInteractionRuntime>(Move(templates),
                                                             Move(parameters.Value()));
}

} // namespace rocks
