#include <AssetRuntime/AssetManager.h>
#include <Engine/Engine.h>
#include <EngineAssets/EngineAssetsSubsystem.h>
#include <EngineAssets/FindAssetManager.h>
#include <World/World.h>

namespace rocks {

AssetManager* FindAssetManager(World& world) noexcept {
    if (auto* const assets = GetEngineSubsystem<EngineAssetsSubsystem>(world)) {
        return &assets->Manager();
    }

    return static_cast<AssetManager*>(world.FindOuterSubsystem(SubsystemKeyOf<AssetManager>()));
}

} // namespace rocks
