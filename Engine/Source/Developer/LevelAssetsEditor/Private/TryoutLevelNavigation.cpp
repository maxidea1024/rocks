#include "TryoutLevelNavigation.h"

#include <Base/Compiler.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelAsset.h>
#include <LevelAssets/LevelBody.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <Object/ObjectAccessContext.h>
#include <World/Navigation/NavigationSystem.h>
#include <WorldBody/WorldBody.h>

#include "LevelCookParts.h"
#include "LevelNavigationLayers.h"

namespace rocks::level_detail {

namespace tryout_level_navigation {

constexpr LogCategory LogTryoutLevelNavigation{"LevelAssets"};

// Tryout을 시작하기 전에 남은 tile을 짓는 시간의 상한(ms)이다. 저장과 같다.
constexpr uint32 TryoutNavigationWaitMilliseconds = 1000;

// 레벨 에셋의 navigation 칸이다. outdated에 낡음 표시를 적는다.
Result<LevelCookBody> StoredNavigation(EditorPackageSet& packages, ObjectHandle package,
                                       bool& outdated) noexcept {
    using Out = Result<LevelCookBody>;
    const ObjectAccessContext access = packages.Access();
    ObjectAccessScope scope(access);
    ObjectRegistry& registry = packages.Registry();
    auto representative = registry.FindChild(access, package, StringView());
    if (!representative) {
        return Out::Failure(representative.Error());
    }

    auto borrowed = registry.Resolve<LevelAsset>(access, representative.Value());
    if (!borrowed) {
        return Out::Failure(borrowed.Error());
    }

    auto asset = borrowed.Value().Get();
    if (!asset) {
        return Out::Failure(asset.Error());
    }

    LevelCookBody stored;
    stored.data = asset.Value()->navigationData;
    stored.codec = asset.Value()->navigationCodec;
    stored.rawBytes = asset.Value()->navigationRawBytes;
#if ROCKS_WITH_EDITOR_DATA
    outdated = asset.Value()->navigationOutdated;
#else
    outdated = false;
#endif
    return Out::Success(stored);
}

// 편집 World의 navmesh를 내보낸다. 저장과 같은 Actor를 뺀다. 돌려주는 값은 ExportLevelData와 같다.
Result<uint32> ExportEdited(Allocator& allocator, World& edit, NavigationSystem& navigation,
                            ObjectHandle level, const TryoutLevelStreaming& streaming,
                            Array<uint8>& out) noexcept {
    Array<WorldLayerType> layerTypes(allocator);
    for (const TryoutLevelStreaming::Layer& layer : streaming.layers) {
        if (auto pushed = layerTypes.TryPushBack(layer.type); !pushed) {
            return Result<uint32>::Failure(pushed.Error());
        }
    }

    Array<ObjectHandle> excluded(allocator);
    if (auto found = FindLayeredNavigationActors(allocator, edit, level, layerTypes.View(),
                                                 streaming.descriptors.View(), {}, excluded);
        !found) {
        return Result<uint32>::Failure(found.Error());
    }

#if ROCKS_WITH_EDITOR_DATA
    (void)navigation.FinishBuild(TryoutNavigationWaitMilliseconds);
#endif
    return navigation.ExportLevelData(level, excluded.View(), out);
}

} // namespace tryout_level_navigation

Result<bool> ReadStoredLevelNavigation(EditorPackageSet& packages, AssetId asset,
                                       Array<uint8>& out) noexcept {
    const EditorPackageInfo* info = packages.Find(asset);
    if (info == nullptr || info->store == nullptr) {
        return Result<bool>::Success(false);
    }

    bool outdated = false;
    auto stored = tryout_level_navigation::StoredNavigation(packages, info->package, outdated);
    if (!stored) {
        return Result<bool>::Failure(stored.Error());
    }

    if (stored.Value().data.IsEmpty()) {
        return Result<bool>::Success(outdated);
    }

    auto bulk = info->store->ReadBulk(stored.Value().data);
    if (!bulk) {
        return Result<bool>::Failure(bulk.Error());
    }

    auto decoded = DecodeWorldBodyBytes(stored.Value().codec, stored.Value().rawBytes,
                                        MaxLevelBodyBytes, bulk.Value(), out);
    if (!decoded) {
        return Result<bool>::Failure(decoded.Error());
    }

    // 압축하지 않은 byte는 저장소의 것이다.
    if (decoded.Value().Data() == out.Data()) {
        return Result<bool>::Success(outdated);
    }

    out.Clear();
    if (auto copied = out.TryAppend(decoded.Value()); !copied) {
        return Result<bool>::Failure(copied.Error());
    }

    return Result<bool>::Success(outdated);
}

Result<void> ReadTryoutNavigation(Allocator& allocator, World& edit, ObjectHandle level,
                                  EditorPackageSet& packages, AssetId asset,
                                  const TryoutLevelStreaming& streaming,
                                  Array<uint8>& out) noexcept {
    out.Clear();
    NavigationSystem* navigation = edit.GetNavigationSystem();
    Result<uint32> exported = Result<uint32>::Failure(ErrorCode::Unsupported);
    Array<uint8> bytes(allocator);
    if (navigation != nullptr) {
        exported = tryout_level_navigation::ExportEdited(allocator, edit, *navigation, level,
                                                         streaming, bytes);
    }

    if (exported) {
        if (exported.Value() > 0) {
            Log::Info(tryout_level_navigation::LogTryoutLevelNavigation,
                      "Level {Level} is played with navigation data that has {Count} tiles still "
                      "pending",
                      asset.value, exported.Value());
        }

        out = Move(bytes);
        return Result<void>::Success();
    }

    Result<void> read = Result<void>::Failure(exported.Error());
    if (exported.Error() == ErrorCode::NotReady || exported.Error() == ErrorCode::Unsupported) {
        const Result<bool> stored = ReadStoredLevelNavigation(packages, asset, out);
        if (stored) {
            Log::Debug(tryout_level_navigation::LogTryoutLevelNavigation,
                       "Level {Level} is played with the {Bytes} bytes of navigation data stored "
                       "in its asset",
                       asset.value, out.Size());
            return Result<void>::Success();
        }

        read = Result<void>::Failure(stored.Error());
    }

    out.Clear();
    if (read.Error() == ErrorCode::OutOfMemory) {
        return read;
    }

    Log::Warning(tryout_level_navigation::LogTryoutLevelNavigation,
                 "Navigation data of level {Level} could not be read ({Error}); the level is "
                 "played without it",
                 asset.value, ErrorCodeName(read.Error()));
    return Result<void>::Success();
}

} // namespace rocks::level_detail
