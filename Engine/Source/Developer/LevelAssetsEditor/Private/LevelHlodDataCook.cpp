#include <LevelAssetsEditor/LevelHlodDataCook.h>

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Diagnostics/Log.h>
#include <LevelAssets/LevelHlodData.generated.h>
#include <LevelAssets/LevelHlodData.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <Object/ObjectRegistry.h>

#include "LevelCookParts.h"
#include "LevelHlodLevels.h"

namespace rocks {

namespace level_hlod_data_cook {

constexpr LogCategory LogLevelHlodDataCook{"LevelAssets"};

Result<void> LevelHlodDataTags(const AssetTypeHookContext& context, AssetTagSink& sink) noexcept {
    if (auto base = context.CallBaseTags(sink); !base) {
        return base;
    }

    auto borrowed = context.registry.Resolve<LevelHlodData>(context.access, context.object);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    const AssetId level = value.Value()->hlodLevel.asset;
    return level.IsNull() ? Result<void>::Success() : sink.AddAsset(HlodLevelTagKey, level);
}

} // namespace level_hlod_data_cook

Result<AssetTypeHookRegistration> RegisterLevelHlodDataHooks(AssetTypeHookTable& table) noexcept {
    AssetTypeHooks hooks;
    hooks.tags = &level_hlod_data_cook::LevelHlodDataTags;
    return table.Register(GeneratedType<LevelHlodData>::Id(), hooks);
}

CookDependencyRule LevelHlodDataCookProcessor::ClassifyCookDependency(
    const AssetIndexEntry& entry, const TargetProfile& profile,
    const PackageDependencyEntry& dependency) const noexcept {
    (void)profile;
    return level_detail::TagPointsAt(entry, HlodLevelTagKey, dependency.asset)
               ? CookDependencyRule::Through
               : CookDependencyRule::Skip;
}

Result<void> LevelHlodDataCookProcessor::Cook(CookContext& context) const noexcept {
    Log::Error(level_hlod_data_cook::LogLevelHlodDataCook,
               "HLOD data {Data} is a bake result and cannot be cooked on its own; cook the level "
               "that owns it and remove the asset from the cook roots",
               context.entry != nullptr ? context.entry->id.value : Guid{});
    return level_detail::LevelCookFail(context, AssetDiagnosticCode::None,
                                       ErrorCode::InvalidArgument);
}

Result<void> RegisterLevelHlodDataCookProcessor(void* state, CookProcessorTable& table) noexcept {
    return state == nullptr
               ? Result<void>::Failure(ErrorCode::InvalidArgument)
               : table.Register(GeneratedType<LevelHlodData>::Id(),
                                *static_cast<const LevelHlodDataCookProcessor*>(state));
}

} // namespace rocks
