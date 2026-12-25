#pragma once

#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>
#include <Core/Text/Name.h>
#include <Terrain/Splines/TerrainSplinePointMesh.h>
#include <Terrain/Splines/TerrainSplineShared.h>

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
    // 메시가 있는 점의 단면들 사이를 깎고 칠하는 값이다(8.13.2절).
    Name layerName;
    bool raisesTerrain = true;
    bool lowersTerrain = true;
    // segment 메시를 이 점에서 올리는 거리다.
    float meshOffset = 0.0f;
    // 점 메시의 배율이다. socket의 자리에도 곱한다.
    Vec3d meshScale = Vec3d(1.0, 1.0, 1.0);
    // 점 메시와 그 설정이다.
    TerrainSplineShared<TerrainSplinePointMesh> mesh;
    // 목록의 자리가 비었거나 객체가 없어졌다(손상된 자료). 다른 값은 뜻이 없다.
    bool isMissing = false;

    // 모양을 만들 수 있는지다. 거짓이면 그 점과 이은 segment를 건너뛴다.
    bool IsUsable() const noexcept {
        return !isMissing && IsFinite();
    }

    // 점에 놓을 메시가 있는지다. 이어진 segment는 그 socket에 붙는다.
    bool HasMesh() const noexcept {
        return !mesh->mesh.IsNull();
    }

    // 모양을 정하는 모든 값이 유한한지다.
    bool IsFinite() const noexcept {
        return location.IsFinite() && rotation.IsFinite() && math::IsFinite(width) &&
               math::IsFinite(layerWidthRatio) && math::IsFinite(sideFalloff) &&
               math::IsFinite(leftSideFalloffFactor) && math::IsFinite(rightSideFalloffFactor) &&
               math::IsFinite(leftSideLayerFalloffFactor) &&
               math::IsFinite(rightSideLayerFalloffFactor) && math::IsFinite(endFalloff) &&
               math::IsFinite(meshOffset) && meshScale.IsFinite();
    }

    friend bool operator==(const TerrainSplinePointValues&,
                           const TerrainSplinePointValues&) noexcept = default;
};

} // namespace rocks
