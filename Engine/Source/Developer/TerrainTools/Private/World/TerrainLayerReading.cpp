#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Error.h>
#include <Object/AssetId.h>
#include <Object/ObjectRegistry.h>
#include <PhysicsAssets/PhysicalMaterial.generated.h>
#include <Terrain/Layers/TerrainLayerInfo.generated.h>
#include <TerrainTools/World/TerrainLayerReading.h>

namespace rocks {

namespace {

// 다른 클래스(TypeMismatch)는 "그 에셋이 아니다"라 InvalidArgument이고 나머지는 그대로다.
ErrorCode TerrainLayerClassError(ErrorCode error) noexcept {
    return error == ErrorCode::TypeMismatch ? ErrorCode::InvalidArgument : error;
}

} // namespace

Result<void> TerrainLayerReading::ReadBlend(ObjectRegistry& registry,
                                            const ObjectAccessContext& access,
                                            ObjectHandle layerInfo,
                                            TerrainPaintLayerBlend& out) noexcept {
    auto info = registry.Resolve<TerrainLayerInfo>(access, layerInfo);
    if (!info) {
        return Result<void>::Failure(TerrainLayerClassError(info.Error()));
    }

    auto pointer = info.Value().Get();
    if (!pointer) {
        return Result<void>::Failure(pointer.Error());
    }

    return pointer.Value()->MakePaintLayerBlend(out);
}

Result<void> TerrainLayerReading::ReadCollision(ObjectRegistry& registry,
                                                const ObjectAccessContext& access,
                                                ObjectHandle layerInfo,
                                                TerrainCollisionLayer& out) noexcept {
    auto info = registry.Resolve<TerrainLayerInfo>(access, layerInfo);
    if (!info) {
        return Result<void>::Failure(TerrainLayerClassError(info.Error()));
    }

    auto pointer = info.Value().Get();
    if (!pointer) {
        return Result<void>::Failure(pointer.Error());
    }

    if (auto valid = pointer.Value()->Validate(); !valid) {
        return valid;
    }

    TerrainCollisionLayer value;
    value.minimumCollisionRelevanceWeight = pointer.Value()->minimumCollisionRelevanceWeight;
    const ObjectHandle physical = pointer.Value()->physicalMaterial.Handle();
    if (!physical.IsNull()) {
        auto material = registry.Resolve<PhysicalMaterial>(access, physical);
        if (!material) {
            return Result<void>::Failure(TerrainLayerClassError(material.Error()));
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

Result<LinearColor> TerrainLayerReading::ReadUsageColor(ObjectRegistry& registry,
                                                        const ObjectAccessContext& access,
                                                        ObjectHandle layerInfo) noexcept {
    auto info = registry.Resolve<TerrainLayerInfo>(access, layerInfo);
    if (!info) {
        return Result<LinearColor>::Failure(TerrainLayerClassError(info.Error()));
    }

    auto pointer = info.Value().Get();
    if (!pointer) {
        return Result<LinearColor>::Failure(pointer.Error());
    }

    return Result<LinearColor>::Success(pointer.Value()->layerUsageDebugColor);
}

Result<float> TerrainLayerReading::ReadHardness(ObjectRegistry& registry,
                                                const ObjectAccessContext& access,
                                                ObjectHandle layerInfo) noexcept {
    auto info = registry.Resolve<TerrainLayerInfo>(access, layerInfo);
    if (!info) {
        return Result<float>::Failure(TerrainLayerClassError(info.Error()));
    }

    auto pointer = info.Value().Get();
    if (!pointer) {
        return Result<float>::Failure(pointer.Error());
    }

    const float hardness = pointer.Value()->hardness;
    return hardness >= 0.0f && hardness <= 1.0f
               ? Result<float>::Success(hardness)
               : Result<float>::Failure(ErrorCode::InvalidArgument);
}

Result<void> TerrainLayerReading::ReadBodyMaterial(ObjectRegistry& registry,
                                                   const ObjectAccessContext& access,
                                                   ObjectHandle physicalMaterial,
                                                   BodyMaterial& out) noexcept {
    // ReadPhysicalBodyMaterial은 실패하면 out을 바꾸지 않는다.
    if (auto read = ReadPhysicalBodyMaterial(registry, access, physicalMaterial, out); !read) {
        // 물리 재질이지만 값이 물리의 범위 밖이면 InvalidArgument다. 다른 클래스와 가른다.
        return Result<void>::Failure(read.Error() == ErrorCode::InvalidArgument
                                         ? ErrorCode::CorruptData
                                         : TerrainLayerClassError(read.Error()));
    }

    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
