#include <Terrain/Splines/TerrainSplinePoint.generated.h>
#include <Terrain/Splines/TerrainSplinePoint.h>

#include <Collision/BodyCollisionDefaults.generated.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <CoreTypeBindings/CoreValueTypes.generated.h>
#include <Object/ValueCopy.h>
#include <Object/ValueSame.h>
#include <Terrain/Splines/TerrainSplineMeshSettings.generated.h>

// 지형 spline의 점이다(Docs/Design/Terrain 8.12.2절).
namespace rocks {

namespace {

bool IsSplineFactor(float value) noexcept {
    return value >= 0.0f && value <= 1.0f;
}

} // namespace

Result<TerrainSplinePointValues> TerrainSplinePoint::Values() const noexcept {
    using Out = Result<TerrainSplinePointValues>;
    if (!(shared_->mesh == mesh) ||
        !detail::SameValue(shared_->materialOverrides, materialOverrides) ||
        !detail::SameValue(shared_->rendering, rendering)) {
        auto copy = TerrainSplinePointMesh::Copy(mesh, materialOverrides, rendering);
        if (!copy) {
            return Out::Failure(copy.Error());
        }

        auto made = TerrainSplineShared<TerrainSplinePointMesh>::Make(Move(copy.Value()));
        if (!made) {
            return Out::Failure(made.Error());
        }

        shared_ = made.Value();
    }

    TerrainSplinePointValues values;
    values.location = location;
    values.rotation = rotation;
    values.width = width;
    values.layerWidthRatio = layerWidthRatio;
    values.sideFalloff = sideFalloff;
    values.leftSideFalloffFactor = leftSideFalloffFactor;
    values.rightSideFalloffFactor = rightSideFalloffFactor;
    values.leftSideLayerFalloffFactor = leftSideLayerFalloffFactor;
    values.rightSideLayerFalloffFactor = rightSideLayerFalloffFactor;
    values.endFalloff = endFalloff;
    values.layerName = layerName;
    values.raisesTerrain = raisesTerrain;
    values.lowersTerrain = lowersTerrain;
    values.meshOffset = meshOffset;
    values.meshScale = meshScale;
    values.mesh = shared_;
    return Out::Success(Move(values));
}

Result<void> TerrainSplinePoint::SetValues(const TerrainSplinePointValues& values) noexcept {
    if (!IsValid(values)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 할당이 드는 값을 먼저 만들어 두고 마지막에 바꾼다. 필드의 할당기는 그대로다.
    SoftObjectRef<StaticMesh> newMesh(mesh.objectPath.GetAllocator());
    Array<SoftObjectRef<MaterialBase>> newOverrides(materialOverrides.GetAllocator());
    TerrainSplineMeshSettings newRendering(rendering.collision.profileName.GetAllocator());
    auto copied = newMesh.TryAssign(values.mesh->mesh);
    if (copied) {
        copied = detail::TryCopyValue(newOverrides, values.mesh->materialOverrides,
                                      materialOverrides.GetAllocator());
    }

    if (copied) {
        copied = detail::TryCopyValue(newRendering, values.mesh->rendering,
                                      rendering.collision.profileName.GetAllocator());
    }

    if (!copied) {
        return copied;
    }

    detail::SwapValues(mesh, newMesh);
    detail::SwapValues(materialOverrides, newOverrides);
    detail::SwapValues(rendering, newRendering);
    shared_ = values.mesh;
    location = values.location;
    rotation = values.rotation;
    width = values.width;
    layerWidthRatio = values.layerWidthRatio;
    sideFalloff = values.sideFalloff;
    leftSideFalloffFactor = values.leftSideFalloffFactor;
    rightSideFalloffFactor = values.rightSideFalloffFactor;
    leftSideLayerFalloffFactor = values.leftSideLayerFalloffFactor;
    rightSideLayerFalloffFactor = values.rightSideLayerFalloffFactor;
    endFalloff = values.endFalloff;
    layerName = values.layerName;
    raisesTerrain = values.raisesTerrain;
    lowersTerrain = values.lowersTerrain;
    meshOffset = values.meshOffset;
    meshScale = values.meshScale;
    return Result<void>::Success();
}

bool TerrainSplinePoint::IsValid(const TerrainSplinePointValues& values) noexcept {
    return values.IsUsable() && values.width >= TerrainSplinePointValues::MinWidth &&
           values.layerWidthRatio >= TerrainSplinePointValues::MinLayerWidthRatio &&
           values.sideFalloff >= 0.0f && IsSplineFactor(values.leftSideFalloffFactor) &&
           IsSplineFactor(values.rightSideFalloffFactor) &&
           IsSplineFactor(values.leftSideLayerFalloffFactor) &&
           IsSplineFactor(values.rightSideLayerFalloffFactor) && values.endFalloff >= 0.0f;
}

} // namespace rocks
