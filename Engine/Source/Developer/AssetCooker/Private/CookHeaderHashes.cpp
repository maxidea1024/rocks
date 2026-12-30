#include <AssetCooker/CookHeaderHashes.h>

// 쿠킹 매니페스트 머리의 설정 해시 셋을 계산한다(Docs/Design/AssetSystem 22.4절 1).
namespace rocks {

Result<CookHeaderHashes> HashCookHeader(const CookConfigContext& context,
                                        const TargetProfile& profile, const CookSettings& settings,
                                        const EngineContentSettings& engineContent) noexcept {
    auto profileHash = HashTargetProfile(context, profile);
    if (!profileHash) {
        return Result<CookHeaderHashes>::Failure(profileHash.Error());
    }

    auto settingsHash = HashCookSettings(context, settings);
    if (!settingsHash) {
        return Result<CookHeaderHashes>::Failure(settingsHash.Error());
    }

    auto contentHash = HashEngineContentSettings(context, engineContent);
    if (!contentHash) {
        return Result<CookHeaderHashes>::Failure(contentHash.Error());
    }

    CookHeaderHashes hashes;
    hashes.profileSettings = profileHash.Value();
    hashes.cookSettings = settingsHash.Value();
    hashes.engineContentSettings = contentHash.Value();
    return Result<CookHeaderHashes>::Success(hashes);
}

} // namespace rocks
