#include "TerrainCookCollisionSource.h"

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainToolsLog.h"
#include "TerrainCookWarnings.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <TerrainTools/World/TerrainLayerReading.h>

namespace rocks::terrain_tools {

namespace {

// 에셋이 없거나 물리 재질이 아니라서 다시 읽어도 같은 결과인 오류인지다. 에디터처럼 엔진 기본
// 재질을 쓴다.
bool CookedMaterialIsMissing(ErrorCode error) noexcept {
    return error == ErrorCode::NotFound || error == ErrorCode::TypeMismatch ||
           error == ErrorCode::InvalidArgument;
}

} // namespace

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

    if (read) {
        return read;
    }

    ErrorCode failure = read.Error();
    if (CookedMaterialIsMissing(failure)) {
        auto pushed =
            PushCookWarning(context_, AssetDiagnosticCode::MissingDependency, physicalMaterial);
        failure = pushed ? ErrorCode::None : pushed.Error();
    } else {
        Log::Error(LogTerrainTools,
                   "Terrain collision cannot be cooked: physical material {Asset} could not be "
                   "read: {Error}",
                   physicalMaterial, ErrorCodeName(failure));
    }

    if (error_ == ErrorCode::None) {
        error_ = failure;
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
