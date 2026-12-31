#include "AbilityCookSupport.h"

#include <Abilities/AbilityTemplateSet.h>
#include <Abilities/TagEffectIssue.h>
#include <Abilities/TagEffectTable.generated.h>
#include <AbilitiesCook/TagEffectTableCook.h>
#include <AssetNugget/NuggetKey.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Containers/Array.h>
#include <Object/ObjectRegistry.h>
#include <Tags/TagDictionary.h>

namespace rocks {

Result<bool> TagEffectTableCookProcessor::WriteDerivedKey(NuggetKeyWriter& writer,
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

Result<void> TagEffectTableCookProcessor::Cook(CookContext& context) const noexcept {
    ObjectRegistry& registry = *context.registry;
    auto table = registry.FindChild(context.access, context.package, StringView());
    if (!table) {
        return AbilityCookFail(context, AssetDiagnosticCode::None, table.Error());
    }

    if (dictionary_ == nullptr) {
        Log::Error(LogAbilitiesCook,
                   "{Path}: the tag effect table cannot be checked without the tag dictionary of "
                   "the project",
                   AbilityCookPath(context));
        return AbilityCookFail(context, AssetDiagnosticCode::None, ErrorCode::DependencyFailed);
    }

    Array<TagEffectIssue> issues(*context.allocator);
    if (auto checked =
            ValidateTagEffectTable(registry, context.access, table.Value(), *dictionary_, issues);
        !checked) {
        return AbilityCookFail(context, AssetDiagnosticCode::None, checked.Error());
    }

    if (!issues.IsEmpty()) {
        for (const TagEffectIssue& issue : issues) {
            Log::Error(LogAbilitiesCook, "{Path}: {Problem} (entry {Entry})",
                       AbilityCookPath(context), DescribeTagEffectIssue(issue.kind), issue.entry);
        }

        return AbilityCookFail(context, AssetDiagnosticCode::InvalidTagEffectTable,
                               ErrorCode::InvalidArgument);
    }

    return WriteCookedPackage(context, 0);
}

Result<void> RegisterTagEffectTableCookProcessor(void* state, CookProcessorTable& table) noexcept {
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return table.Register(TypeIdOf<TagEffectTable>(),
                          *static_cast<TagEffectTableCookProcessor*>(state));
}

} // namespace rocks
