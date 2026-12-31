#include "TerrainCookCollisionSource.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainToolsLog.h"
#include "TerrainCookWarnings.h"

#include <AssetDatabase/AssetIndex.h>
#include <Collision/BodyMaterial.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <TerrainTools/World/TerrainLayerReading.h>

namespace rocks::terrain_tools {

namespace {

// 물리 재질 패키지를 열지 못한 오류가 "그 에셋이 프로젝트에 없다"인지다. 색인이 있으면 색인이
// 정한다. 있는 에셋이 의존을 찾지 못해 낸 NotFound는 없는 에셋이 아니다.
bool CookedMaterialIsMissing(const AssetIndex* index, const AssetId& asset,
                             ErrorCode openError) noexcept {
    if (index == nullptr) {
        return openError == ErrorCode::NotFound;
    }

    auto entry = index->FindById(asset);
    return !entry && entry.Error() == ErrorCode::NotFound;
}

// 읽은 대표 에셋이 물리 재질 클래스가 아니라는 오류인지다.
bool CookedMaterialIsWrongClass(ErrorCode readError) noexcept {
    return readError == ErrorCode::TypeMismatch || readError == ErrorCode::InvalidArgument;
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
    // 에셋이 없거나 물리 재질이 아니면 다시 읽어도 같은 결과다. 에디터처럼 엔진 기본 재질을 쓴다.
    bool useDefault = false;
    {
        ObjectAccessScope scope(context_.access);
        auto asset = OpenRepresentative(physicalMaterial);
        if (!asset) {
            read = Result<void>::Failure(asset.Error());
            useDefault = CookedMaterialIsMissing(context_.index, physicalMaterial, asset.Error());
        } else {
            read = TerrainLayerReading::ReadBodyMaterial(*context_.registry, context_.access,
                                                         asset.Value(), out);
            useDefault = !read && CookedMaterialIsWrongClass(read.Error());
        }
    }

    if (read && (!IsValidBodyMaterial(out) || out.source != physicalMaterial)) {
        read = Result<void>::Failure(ErrorCode::CorruptData);
    }

    if (read) {
        return read;
    }

    ErrorCode failure = read.Error();
    if (useDefault) {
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
