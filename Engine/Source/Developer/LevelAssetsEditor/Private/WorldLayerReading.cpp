#include "WorldLayerReading.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Base/Compiler.h>
#include <LevelAssets/WorldLayerAsset.generated.h>
#include <LevelAssets/WorldLayerAsset.h>
#include <Object/ObjectAccessContext.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>

namespace rocks::level_detail {

Result<void> ListMapWorldLayers(World& world, ObjectHandle level, Array<AssetId>& out) noexcept {
    return world.With<WorldSettings>(
        world.LevelWorldSettings(level), [&out](WorldSettings& settings) noexcept {
            auto added = out.TryReserve(out.Size() + settings.streaming.layers.Size());
            for (const WorldLayerEntry& entry : settings.streaming.layers) {
                if (added) {
                    added = out.TryPushBack(entry.layer.asset);
                }
            }

            return added;
        });
}

Result<WorldLayerFacts> ReadWorldLayer(EditorPackageSet& packages, AssetId id) noexcept {
    using Out = Result<WorldLayerFacts>;
#if ROCKS_WITH_EDITOR_DATA
    WorldLayerFacts facts;
    if (packages.Find(id) == nullptr) {
        auto indexed = packages.Index()->FindById(id);
        if (!indexed && indexed.Error() == ErrorCode::NotFound) {
            return Out::Success(facts);
        }
    }

    auto package = packages.Open(id);
    if (!package) {
        return Out::Failure(package.Error());
    }

    // 층 에셋은 편집기 패키지 Registry에 있다.
    const ObjectAccessContext access = packages.Access();
    ObjectAccessScope scope(access);
    auto asset = packages.Registry().FindChild(access, package.Value(), StringView());
    if (!asset) {
        return Out::Failure(asset.Error());
    }

    auto borrowed = packages.Registry().Resolve<WorldLayerAsset>(access, asset.Value());
    if (!borrowed) {
        return Out::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Out::Failure(value.Error());
    }

    facts.type = value.Value()->layerType;
    facts.debugColor = value.Value()->debugColor.ToSRGB();
    facts.exists = true;
    return Out::Success(facts);
#else
    (void)packages;
    (void)id;
    return Out::Failure(ErrorCode::Unsupported);
#endif
}

} // namespace rocks::level_detail
