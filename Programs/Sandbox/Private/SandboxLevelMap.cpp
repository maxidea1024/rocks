#include "SandboxLevelMap.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Engine/Engine.h>
#include <EngineAssets/EngineAssetsSubsystem.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelAsset.h>
#include <LevelAssets/LevelLoader.h>
#include <Object/SoftObjectRef.h>

namespace sandbox {

namespace {

constexpr rocks::LogCategory LogSandboxMap{"Sandbox.Map"};

} // namespace

void SandboxLevelMap::Apply(rocks::GameInstanceConfig& config) noexcept {
    config.worldSubsystems = {};
    config.moduleSubsystems = true;
    config.defaultMap = rocks::MapDesc{};
    config.defaultMap.name = path_;
    config.defaultMap.prepare = &Prepare;
    config.defaultMap.prepareContext = this;
    config.defaultMap.populate = &Populate;
    config.defaultMap.populateContext = this;
}

rocks::Result<rocks::PreparedLevel> SandboxLevelMap::Prepare(rocks::World& world,
                                                             void* context) noexcept {
    using namespace rocks;

    const auto& map = *static_cast<const SandboxLevelMap*>(context);
    auto* assets = GetEngineSubsystem<EngineAssetsSubsystem>(world);
    auto* loader = world.GetSubsystem<LevelLoader>();
    if (assets == nullptr || loader == nullptr) {
        Log::Error(LogSandboxMap,
                   "Level {Map} needs cooked assets and the level loader; pass "
                   "--set=asset.cooked_root=<cook>",
                   map.path_);
        return Result<PreparedLevel>::Failure(ErrorCode::NotReady);
    }

    auto id = assets->Manager().FindByPath(map.path_);
    if (!id) {
        Log::Error(LogSandboxMap, "Level {Map} is not in the cook at {Root}: {Error}", map.path_,
                   assets->CookedRoot(), ErrorCodeName(id.Error()));
        return Result<PreparedLevel>::Failure(id.Error());
    }

    SoftObjectRef<LevelAsset> level(map.allocator_);
    if (auto assigned = level.TryAssign(id.Value(), StringView()); !assigned) {
        return Result<PreparedLevel>::Failure(assigned.Error());
    }

    LevelLoadOptions options;
    options.main = true;
    return loader->PrepareLevelNow(level, options);
}

rocks::Result<void> SandboxLevelMap::Populate(rocks::World& world, rocks::PreparedLevel* prepared,
                                              void* context) noexcept {
    using namespace rocks;

    const auto& map = *static_cast<const SandboxLevelMap*>(context);
    if (prepared == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto adopted = AdoptPreparedLevel(world, Move(*prepared));
    if (!adopted) {
        Log::Error(LogSandboxMap, "Level {Map} could not be adopted: {Error}", map.path_,
                   ErrorCodeName(adopted.Error()));
        return Result<void>::Failure(adopted.Error());
    }

    Log::Info(LogSandboxMap, "Opened level {Map}", map.path_);
    return Result<void>::Success();
}

} // namespace sandbox
