#include "AbilityCookSupport.h"

#include <Abilities/AbilityEffect.generated.h>
#include <Abilities/AbilityEffectIssue.h>
#include <Abilities/AbilityTemplateSet.h>
#include <AbilitiesCook/AbilityEffectCook.h>
#include <AssetNugget/NuggetKey.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Object/ObjectRegistry.h>
#include <Tags/TagDictionary.h>

namespace rocks {
namespace {

// 잘못마다 한 줄을 남긴다.
void ReportIssues(StringView path, const Array<AbilityEffectIssue>& issues) noexcept {
    for (const AbilityEffectIssue& issue : issues) {
        Log::Error(LogAbilitiesCook, "{Path}: {Problem} ({Part} {Item})", path,
                   DescribeAbilityEffectIssue(issue), AbilityEffectPartName(issue.part),
                   issue.item);
    }
}

} // namespace

Result<bool> AbilityEffectCookProcessor::WriteDerivedKey(NuggetKeyWriter& writer,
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

Result<void> AbilityEffectCookProcessor::Cook(CookContext& context) const noexcept {
    ObjectRegistry& registry = *context.registry;
    auto effect = registry.FindChild(context.access, context.package, StringView());
    if (!effect) {
        return AbilityCookFail(context, AssetDiagnosticCode::None, effect.Error());
    }

    if (dictionary_ == nullptr) {
        Log::Error(LogAbilitiesCook,
                   "{Path}: the ability effect cannot be checked without the tag dictionary of "
                   "the project",
                   AbilityCookPath(context));
        return AbilityCookFail(context, AssetDiagnosticCode::None, ErrorCode::DependencyFailed);
    }

    Array<AbilityEffectIssue> issues(*context.allocator);
    if (auto checked =
            ValidateAbilityEffect(registry, context.access, effect.Value(), *dictionary_, issues);
        !checked) {
        return AbilityCookFail(context, AssetDiagnosticCode::None, checked.Error());
    }

    if (!issues.IsEmpty()) {
        ReportIssues(AbilityCookPath(context), issues);
        return AbilityCookFail(context, AssetDiagnosticCode::InvalidAbilityEffect,
                               ErrorCode::InvalidArgument);
    }

    return WriteCookedPackage(context, 0);
}

Result<void> RegisterAbilityEffectCookProcessor(void* state, CookProcessorTable& table) noexcept {
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    AbilityEffectCookProcessor& processor = *static_cast<AbilityEffectCookProcessor*>(state);
    auto attributes = HashAbilityAttributeSets(*processor.allocator_, table.Types());
    if (!attributes) {
        return Result<void>::Failure(attributes.Error());
    }

    processor.attributes_ = attributes.Value();
    return table.Register(TypeIdOf<AbilityEffect>(), processor);
}

} // namespace rocks
