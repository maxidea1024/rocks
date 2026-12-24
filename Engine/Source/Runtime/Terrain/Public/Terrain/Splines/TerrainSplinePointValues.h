#pragma once

#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>

namespace rocks {

// 지형 spline 점 하나의 값이다(Docs/Design/Terrain 8.12.2절 — UE ULandscapeSplineControlPoint의
// 모양 값). 객체 TerrainSplinePoint의 값 사본이고 곡선 계산(TerrainSplineGeometry.h)이 읽는다.
// 필드의 뜻과 범위는 TerrainSplinePoint와 같다. 자리와 회전은 spline component의 좌표다.
struct TerrainSplinePointValues {
    // 폭과 비율의 하한이다(UE ULandscapeSplineControlPoint::PostEditChangeProperty).
    static constexpr float MinWidth = 0.001f;
    static constexpr float MinLayerWidthRatio = 0.01f;

    Vec3d location;
    Rotator<double> rotation;
    float width = 1000.0f;
    float layerWidthRatio = 1.0f;
    float sideFalloff = 1000.0f;
    float leftSideFalloffFactor = 1.0f;
    float rightSideFalloffFactor = 1.0f;
    float leftSideLayerFalloffFactor = 0.5f;
    float rightSideLayerFalloffFactor = 0.5f;
    float endFalloff = 2000.0f;
    // 목록의 자리가 비었거나 객체가 없어졌다(손상된 자료). 다른 값은 뜻이 없다.
    bool isMissing = false;

    // 모양을 만들 수 있는지다. 거짓이면 그 점과 이은 segment를 건너뛴다.
    bool IsUsable() const noexcept {
        return !isMissing && IsFinite();
    }

    // 모든 값이 유한한지다.
    bool IsFinite() const noexcept {
        return location.IsFinite() && rotation.IsFinite() && math::IsFinite(width) &&
               math::IsFinite(layerWidthRatio) && math::IsFinite(sideFalloff) &&
               math::IsFinite(leftSideFalloffFactor) && math::IsFinite(rightSideFalloffFactor) &&
               math::IsFinite(leftSideLayerFalloffFactor) &&
               math::IsFinite(rightSideLayerFalloffFactor) && math::IsFinite(endFalloff);
    }

    friend bool operator==(const TerrainSplinePointValues&,
                           const TerrainSplinePointValues&) noexcept = default;
};

} // namespace rocks
