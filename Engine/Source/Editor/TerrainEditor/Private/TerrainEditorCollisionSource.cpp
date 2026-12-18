#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainEditorAssetOpen.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Error.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <PhysicsAssets/PhysicalMaterial.generated.h>
#include <Terrain/Layers/TerrainLayerInfo.generated.h>
#include <TerrainEditor/TerrainEditorCollisionSource.h>

namespace rocks {

Result<void> TerrainEditorCollisionSource::FindLayer(const AssetId& layerInfo,
                                                     TerrainCollisionLayer& out) noexcept {
    auto opened = TerrainEditorOpenAsset(services_, layerInfo);
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    ObjectRegistry& registry = opened.Value().set->Registry();
    const ObjectAccessContext access = opened.Value().set->Access();
    auto info = registry.Resolve<TerrainLayerInfo>(access, opened.Value().representative);
    if (!info) {
        return Result<void>::Failure(TerrainEditorAssetClassError(info.Error()));
    }

    auto pointer = info.Value().Get();
    if (!pointer) {
        return Result<void>::Failure(pointer.Error());
    }

    TerrainCollisionLayer value;
    value.minimumCollisionRelevanceWeight = pointer.Value()->minimumCollisionRelevanceWeight;
    const ObjectHandle physical = pointer.Value()->physicalMaterial.Handle();
    if (!physical.IsNull()) {
        auto material = registry.Resolve<PhysicalMaterial>(access, physical);
        if (!material) {
            return Result<void>::Failure(TerrainEditorAssetClassError(material.Error()));
        }

        auto materialPointer = material.Value().Get();
        if (!materialPointer) {
            return Result<void>::Failure(materialPointer.Error());
        }

        // body 재질 소스는 대표 에셋 id다(MakeBodyMaterial과 같은 규칙 — 대표가 아니면 null).
        value.physicalMaterial = materialPointer.Value()->Id();
        if (value.physicalMaterial.IsNull()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    out = value;
    return Result<void>::Success();
}

Result<void> TerrainEditorCollisionSource::FindBodyMaterial(const AssetId& physicalMaterial,
                                                            BodyMaterial& out) noexcept {
    auto opened = TerrainEditorOpenAsset(services_, physicalMaterial);
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    // 다른 클래스는 FindLayer와 같은 InvalidArgument다(ReadPhysicalBodyMaterial은 실패하면 out을
    // 바꾸지 않는다).
    EditorPackageSet& set = *opened.Value().set;
    if (auto read = ReadPhysicalBodyMaterial(set.Registry(), set.Access(),
                                             opened.Value().representative, out);
        !read) {
        return Result<void>::Failure(TerrainEditorAssetClassError(read.Error()));
    }

    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
