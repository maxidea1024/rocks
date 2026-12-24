#include <Terrain/Splines/TerrainSplinePoint.generated.h>
#include <Terrain/Splines/TerrainSplinePoint.h>

#include <Core/Error.h>

// 지형 spline의 점이다(Docs/Design/Terrain 8.12.2절).
namespace rocks {

namespace {

bool IsSplineFactor(float value) noexcept {
    return value >= 0.0f && value <= 1.0f;
}

} // namespace

TerrainSplinePointValues TerrainSplinePoint::Values() const noexcept {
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
    return values;
}

Result<void> TerrainSplinePoint::SetValues(const TerrainSplinePointValues& values) noexcept {
    if (!IsValid(values)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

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
    return Result<void>::Success();
}

bool TerrainSplinePoint::IsValid(const TerrainSplinePointValues& values) noexcept {
    return values.IsFinite() && values.width >= TerrainSplinePointValues::MinWidth &&
           values.layerWidthRatio >= TerrainSplinePointValues::MinLayerWidthRatio &&
           values.sideFalloff >= 0.0f && IsSplineFactor(values.leftSideFalloffFactor) &&
           IsSplineFactor(values.rightSideFalloffFactor) &&
           IsSplineFactor(values.leftSideLayerFalloffFactor) &&
           IsSplineFactor(values.rightSideLayerFalloffFactor) && values.endFalloff >= 0.0f;
}

} // namespace rocks
