#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Error.h>
#include <Core/Text/NamePool.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <TerrainTools/World/TerrainLayerReading.h>
#include <TerrainTools/World/TerrainPackageLayers.h>

namespace rocks {

Result<void> TerrainPackageLayers::Find(const AssetId& layerInfo,
                                        TerrainPaintLayerBlend& out) noexcept {
    ObjectAccessScope scope(packages_.Access());
    auto asset = OpenRepresentative(layerInfo);
    if (!asset) {
        return Result<void>::Failure(asset.Error());
    }

    TerrainPaintLayerBlend value;
    if (auto read = TerrainLayerReading::ReadBlend(packages_.Registry(), packages_.Access(),
                                                   asset.Value(), value);
        !read) {
        return read;
    }

    auto layerName = ToWorldName(value.layerName);
    auto blendGroup = ToWorldName(value.blendGroup);
    if (!layerName || !blendGroup) {
        return Result<void>::Failure(!layerName ? layerName.Error() : blendGroup.Error());
    }

    value.layerName = layerName.Value();
    value.blendGroup = blendGroup.Value();
    out = value;
    return Result<void>::Success();
}

Result<void> TerrainPackageLayers::FindLayer(const AssetId& layerInfo,
                                             TerrainCollisionLayer& out) noexcept {
    ObjectAccessScope scope(packages_.Access());
    auto asset = OpenRepresentative(layerInfo);
    return asset ? TerrainLayerReading::ReadCollision(packages_.Registry(), packages_.Access(),
                                                      asset.Value(), out)
                 : Result<void>::Failure(asset.Error());
}

Result<void> TerrainPackageLayers::FindBodyMaterial(const AssetId& physicalMaterial,
                                                    BodyMaterial& out) noexcept {
    ObjectAccessScope scope(packages_.Access());
    auto asset = OpenRepresentative(physicalMaterial);
    return asset ? TerrainLayerReading::ReadBodyMaterial(packages_.Registry(), packages_.Access(),
                                                         asset.Value(), out)
                 : Result<void>::Failure(asset.Error());
}

Result<LinearColor> TerrainPackageLayers::Find(const AssetId& layerInfo) noexcept {
    ObjectAccessScope scope(packages_.Access());
    auto asset = OpenRepresentative(layerInfo);
    return asset ? TerrainLayerReading::ReadUsageColor(packages_.Registry(), packages_.Access(),
                                                       asset.Value())
                 : Result<LinearColor>::Failure(asset.Error());
}

Result<float> TerrainPackageLayers::FindHardness(const AssetId& layerInfo) noexcept {
    ObjectAccessScope scope(packages_.Access());
    auto asset = OpenRepresentative(layerInfo);
    return asset ? TerrainLayerReading::ReadHardness(packages_.Registry(), packages_.Access(),
                                                     asset.Value())
                 : Result<float>::Failure(asset.Error());
}

Result<ObjectHandle> TerrainPackageLayers::OpenRepresentative(const AssetId& asset) noexcept {
    // 열린 패키지면 Open은 그 handle만 준다.
    auto package = packages_.Open(asset);
    if (!package) {
        return package;
    }

    return packages_.Registry().FindChild(packages_.Access(), package.Value(), StringView());
}

Result<Name> TerrainPackageLayers::ToWorldName(Name name) noexcept {
    NamePool* source = packages_.Registry().Names();
    if (name.IsNone() || source == &names_) {
        return Result<Name>::Success(name);
    }

    if (source == nullptr) {
        return Result<Name>::Failure(ErrorCode::NotFound);
    }

    auto text = source->Acquire(name);
    if (!text) {
        return Result<Name>::Failure(text.Error());
    }

    return names_.TryIntern(text.Value().View());
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
