#include "AbilityCookSupport.h"

#include <Abilities/AbilityDefinition.generated.h>
#include <Abilities/AbilityDefinitionIssue.h>
#include <Abilities/AbilityTemplateSet.h>
#include <AbilitiesCook/AbilityDefinitionCook.h>
#include <AssetNugget/NuggetKey.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Containers/Array.h>
#include <Object/ObjectRegistry.h>
#include <Tags/TagDictionary.h>

namespace rocks {

Result<bool> AbilityDefinitionCookProcessor::WriteDerivedKey(
    NuggetKeyWriter& writer, const AssetIndexEntry& entry, const AssetIndex& index) const noexcept {
    (void)entry;
    (void)index;
    if (dictionary_ == nullptr) {
        return Result<bool>::Success(false);
    }

    writer.WriteDigest(dictionary_->Hash());
    return Result<bool>::Success(true);
}

Result<void> AbilityDefinitionCookProcessor::Cook(CookContext& context) const noexcept {
    ObjectRegistry& registry = *context.registry;
    auto definition = registry.FindChild(context.access, context.package, StringView());
    if (!definition) {
        return AbilityCookFail(context, AssetDiagnosticCode::None, definition.Error());
    }

    if (dictionary_ == nullptr) {
        Log::Error(LogAbilitiesCook,
                   "{Path}: the ability definition cannot be checked without the tag dictionary of "
                   "the project",
                   AbilityCookPath(context));
        return AbilityCookFail(context, AssetDiagnosticCode::None, ErrorCode::DependencyFailed);
    }

    Array<AbilityDefinitionIssue> issues(*context.allocator);
    if (auto checked = ValidateAbilityDefinition(registry, context.access, definition.Value(),
                                                 *dictionary_, issues);
        !checked) {
        return AbilityCookFail(context, AssetDiagnosticCode::None, checked.Error());
    }

    if (!issues.IsEmpty()) {
        for (const AbilityDefinitionIssue& issue : issues) {
            Log::Error(LogAbilitiesCook, "{Path}: {Problem} ({Part} {Item})",
                       AbilityCookPath(context), DescribeAbilityDefinitionIssue(issue.kind),
                       AbilityDefinitionPartName(issue.part), issue.item);
        }

        return AbilityCookFail(context, AssetDiagnosticCode::InvalidAbilityDefinition,
                               ErrorCode::InvalidArgument);
    }

    return WriteCookedPackage(context, 0);
}

Result<void> RegisterAbilityDefinitionCookProcessor(void* state,
                                                    CookProcessorTable& table) noexcept {
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return table.Register(TypeIdOf<AbilityDefinition>(),
                          *static_cast<AbilityDefinitionCookProcessor*>(state));
}

} // namespace rocks
