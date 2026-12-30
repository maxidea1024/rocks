#include <AssetCooker/CookHeaderHashes.h>
#include <AssetCooker/CookKeys.h>
#include <AssetCooker/EditorSourceManifest.h>
#include <Core/Build/BuildInfo.h>
#include <Core/Move.h>
#include <TargetProfiles/TargetProfile.h>

// 에디터 원천 매니페스트 머리를 만든다(Docs/Design/AssetSystem 22.4절 1).
namespace rocks {

Result<void> MakeEditorSourceManifest(const CookConfigContext& context,
                                      const TargetProfile& profile, const CookSettings& settings,
                                      const EngineContentSettings& engineContent,
                                      CookedManifest& out) noexcept {
    Allocator& allocator = out.entries.GetAllocator();
    out = CookedManifest(allocator);
    auto build = [&]() noexcept -> Result<void> {
        auto hashes = HashCookHeader(context, profile, settings, engineContent);
        if (!hashes) {
            return Result<void>::Failure(hashes.Error());
        }

        if (auto assigned = out.profileId.TryAssign(profile.id.View()); !assigned) {
            return assigned;
        }

        if (auto made = MakeCookedManifestBackends(allocator, profile, out.backends); !made) {
            return made;
        }

        out.profileSettings = hashes.Value().profileSettings;
        out.cookSettings = hashes.Value().cookSettings;
        out.engineContentSettings = hashes.Value().engineContentSettings;
        out.shaderSettings = CookedManifestShaderSettingsOf(profile);
        out.cookerVersion = CookerVersion;
        out.cookedBy = build::CurrentEngineVersion();
        return Result<void>::Success();
    };
    if (auto built = build(); !built) {
        out = CookedManifest(allocator);
        return built;
    }

    return Result<void>::Success();
}

} // namespace rocks
