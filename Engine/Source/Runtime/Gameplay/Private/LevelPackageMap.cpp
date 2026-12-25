#include <AssetRuntime/AssetManager.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Gameplay/LevelPackageMap.h>
#include <LevelAssets/LevelAdopt.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelAsset.h>
#include <LevelAssets/LevelLoader.h>
#include <Object/SoftObjectRef.h>
#include <World/World.h>

#include "GameplayAllocator.h"

// 레벨 패키지를 여는 맵이다(Docs/Design/EngineRuntime 40장 ERD230).
namespace rocks {

namespace {

// 열 수 없는 이유를 남기고 그 오류로 실패한다.
Result<PreparedLevel> FailLevelPackageMap(StringView path, StringView reason,
                                          ErrorCode error) noexcept {
    Log::Error(LogGameplay, "Level package {Level} cannot be opened as a map: {Reason} ({Error})",
               path, reason, ErrorCodeName(error));
    return Result<PreparedLevel>::Failure(error);
}

// 상태가 없도록 경로는 World 이름에서 읽는다(OpenWorld가 맵 이름을 World 이름으로 준다).
Result<PreparedLevel> PrepareLevelPackageMap(World& world, void*) noexcept {
    const StringView path = world.Name();
    LevelLoader* loader = world.GetSubsystem<LevelLoader>();
    if (loader == nullptr) {
        return FailLevelPackageMap(path, "the world has no LevelLoader", ErrorCode::NotFound);
    }

    const AssetManager* manager = loader->Manager();
    if (manager == nullptr) {
        return FailLevelPackageMap(path, "the engine has no asset manager", ErrorCode::Unsupported);
    }

    auto asset = manager->FindByPath(path);
    if (!asset) {
        return FailLevelPackageMap(path, "the asset is not in the loaded content", asset.Error());
    }

    SoftObjectRef<LevelAsset> level(detail::GameplayAllocator());
    if (auto assigned = level.TryAssign(asset.Value(), StringView()); !assigned) {
        return FailLevelPackageMap(path, "the asset reference could not be made", assigned.Error());
    }

    LevelLoadOptions options;
    options.main = true;
    return loader->PrepareLevelNow(level, options);
}

Result<void> PopulateLevelPackageMap(World& world, PreparedLevel* prepared, void*) noexcept {
    if (prepared == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto adopted = AdoptPreparedLevel(world, Move(*prepared));
    return adopted ? Result<void>::Success() : Result<void>::Failure(adopted.Error());
}

} // namespace

MapDesc LevelPackageMap(StringView path, StringView options) noexcept {
    MapDesc map;
    map.name = path;
    map.options = options;
    map.prepare = &PrepareLevelPackageMap;
    map.populate = &PopulateLevelPackageMap;
    return map;
}

} // namespace rocks
