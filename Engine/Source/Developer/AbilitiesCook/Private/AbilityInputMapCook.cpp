#include "AbilityCookSupport.h"

#include <Abilities/AbilityInputIssue.h>
#include <Abilities/AbilityInputMap.generated.h>
#include <Abilities/AbilityTemplateSet.h>
#include <AbilitiesCook/AbilityInputMapCook.h>
#include <AssetNugget/NuggetKey.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Containers/Array.h>
#include <Object/ObjectRegistry.h>
#include <Tags/TagDictionary.h>

namespace rocks {

Result<bool> AbilityInputMapCookProcessor::WriteDerivedKey(NuggetKeyWriter& writer,
                                                           const AssetIndexEntry& entry,
                                                           const AssetIndex& index) const noexcept {
    (void)entry;
    (void)index;
    if (dictionary_ == nullptr) {
        return Result<bool>::Success(false);
    }

    writer.WriteDigest(dictionary_->Hash());
    return Result<bool>::Success(true);
}

Result<void> AbilityInputMapCookProcessor::Cook(CookContext& context) const noexcept {
    ObjectRegistry& registry = *context.registry;
    auto map = registry.FindChild(context.access, context.package, StringView());
    if (!map) {
        return AbilityCookFail(context, AssetDiagnosticCode::None, map.Error());
    }

    if (dictionary_ == nullptr) {
        Log::Error(LogAbilitiesCook,
                   "{Path}: the ability input map cannot be checked without the tag dictionary of "
                   "the project",
                   AbilityCookPath(context));
        return AbilityCookFail(context, AssetDiagnosticCode::None, ErrorCode::DependencyFailed);
    }

    Array<AbilityInputIssue> issues(*context.allocator);
    if (auto checked =
            ValidateAbilityInputMap(registry, context.access, map.Value(), *dictionary_, issues);
        !checked) {
        return AbilityCookFail(context, AssetDiagnosticCode::None, checked.Error());
    }

    if (!issues.IsEmpty()) {
        for (const AbilityInputIssue& issue : issues) {
            Log::Error(LogAbilitiesCook, "{Path}: {Problem} ({Field} {Entry})",
                       AbilityCookPath(context), DescribeAbilityInputIssue(issue.kind),
                       DescribeAbilityInputUse(issue.use), issue.entry);
        }

        return AbilityCookFail(context, AssetDiagnosticCode::InvalidAbilityInputMap,
                               ErrorCode::InvalidArgument);
    }

    return WriteCookedPackage(context, 0);
}

Result<void> RegisterAbilityInputMapCookProcessor(void* state, CookProcessorTable& table) noexcept {
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return table.Register(TypeIdOf<AbilityInputMap>(),
                          *static_cast<AbilityInputMapCookProcessor*>(state));
}

} // namespace rocks
