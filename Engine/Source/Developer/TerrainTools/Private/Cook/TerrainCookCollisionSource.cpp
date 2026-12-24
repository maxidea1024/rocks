#include "TerrainCookCollisionSource.h"

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainCookWarnings.h"

#include <Core/Error.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <TerrainTools/World/TerrainLayerReading.h>

namespace rocks::terrain_tools {

Result<void> TerrainCookCollisionSource::FindLayer(const AssetId& layerInfo,
                                                   TerrainCollisionLayer& out) noexcept {
    ObjectAccessScope scope(context_.access);
    auto asset = OpenRepresentative(layerInfo);
    return asset ? TerrainLayerReading::ReadCollision(*context_.registry, context_.access,
                                                      asset.Value(), out)
                 : Result<void>::Failure(asset.Error());
}

Result<void> TerrainCookCollisionSource::FindBodyMaterial(const AssetId& physicalMaterial,
                                                          BodyMaterial& out) noexcept {
    Result<void> read = Result<void>::Success();
    {
        ObjectAccessScope scope(context_.access);
        auto asset = OpenRepresentative(physicalMaterial);
        read = asset ? TerrainLayerReading::ReadBodyMaterial(*context_.registry, context_.access,
                                                             asset.Value(), out)
                     : Result<void>::Failure(asset.Error());
    }

    if (!read) {
        if (auto pushed =
                PushCookWarning(context_, AssetDiagnosticCode::MissingDependency, physicalMaterial);
            !pushed) {
            warningError_ = pushed.Error();
        }
    }

    return read;
}

Result<ObjectHandle> TerrainCookCollisionSource::OpenRepresentative(const AssetId& asset) noexcept {
    auto package = context_.dependencies->Open(asset, nullptr);
    if (!package) {
        return package;
    }

    return context_.registry->FindChild(context_.access, package.Value(), StringView());
}

} // namespace rocks::terrain_tools

#endif // ROCKS_WITH_EDITOR_DATA
