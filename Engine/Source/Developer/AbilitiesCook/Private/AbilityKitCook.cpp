#include "AbilityCookSupport.h"

#include <Abilities/AbilityKit.generated.h>
#include <Abilities/AbilityKitIssue.h>
#include <Abilities/AbilityTemplateSet.h>
#include <AbilitiesCook/AbilityKitCook.h>
#include <AssetNugget/NuggetKey.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Containers/Array.h>
#include <Object/ObjectRegistry.h>
#include <Tags/TagDictionary.h>

namespace rocks {

Result<bool> AbilityKitCookProcessor::WriteDerivedKey(NuggetKeyWriter& writer,
                                                      const AssetIndexEntry& entry,
                                                      const AssetIndex& index) const noexcept {
    (void)entry;
    (void)index;
    if (dictionary_ == nullptr) {
        return Result<bool>::Success(false);
    }

    writer.WriteDigest(dictionary_->Hash());
    writer.WriteDigest(attributes_);
    return Result<bool>::Success(true);
}

Result<void> AbilityKitCookProcessor::Cook(CookContext& context) const noexcept {
    ObjectRegistry& registry = *context.registry;
    auto kit = registry.FindChild(context.access, context.package, StringView());
    if (!kit) {
        return AbilityCookFail(context, AssetDiagnosticCode::None, kit.Error());
    }

    if (dictionary_ == nullptr) {
        Log::Error(LogAbilitiesCook,
                   "{Path}: the ability kit cannot be checked without the tag dictionary of "
                   "the project",
                   AbilityCookPath(context));
        return AbilityCookFail(context, AssetDiagnosticCode::None, ErrorCode::DependencyFailed);
    }

    Array<AbilityKitIssue> issues(*context.allocator);
    if (auto checked =
            ValidateAbilityKit(registry, context.access, kit.Value(), *dictionary_, issues);
        !checked) {
        return AbilityCookFail(context, AssetDiagnosticCode::None, checked.Error());
    }

    if (!issues.IsEmpty()) {
        for (const AbilityKitIssue& issue : issues) {
            Log::Error(LogAbilitiesCook, "{Path}: {Problem} ({Part} {Item})",
                       AbilityCookPath(context), DescribeAbilityKitIssue(issue.kind),
                       AbilityKitPartName(issue.part), issue.item);
        }

        return AbilityCookFail(context, AssetDiagnosticCode::InvalidAbilityKit,
                               ErrorCode::InvalidArgument);
    }

    return WriteCookedPackage(context, 0);
}

Result<void> RegisterAbilityKitCookProcessor(void* state, CookProcessorTable& table) noexcept {
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    AbilityKitCookProcessor& processor = *static_cast<AbilityKitCookProcessor*>(state);
    auto attributes = HashAbilityAttributeSets(*processor.allocator_, table.Types());
    if (!attributes) {
        return Result<void>::Failure(attributes.Error());
    }

    processor.attributes_ = attributes.Value();
    return table.Register(TypeIdOf<AbilityKit>(), processor);
}

} // namespace rocks
