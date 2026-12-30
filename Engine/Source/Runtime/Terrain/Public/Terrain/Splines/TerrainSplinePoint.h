#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Material/MaterialBase.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <Object/SoftObjectRef.h>
#include <Terrain/Splines/TerrainSplineMeshSettings.h>
#include <Terrain/Splines/TerrainSplinePointMesh.h>
#include <Terrain/Splines/TerrainSplinePointValues.h>
#include <Terrain/Splines/TerrainSplineShared.h>

namespace rocks {

// 지형 spline의 점 하나다(Docs/Design/Terrain 8.12.2절 — UE ULandscapeSplineControlPoint).
// TerrainSplinesComponent::points의 하위 객체다. segment(TerrainSplineSegment)가 두 점을 잇고, 그
// 모양대로 spline edit layer가 지형을 깎고 칠한다. 이어진 segment는 여기 두지 않는다: component의
// segment 목록에서 구한다. 자리와 회전은 component의 좌표다.
//
// 만들기, 지우기, 잇기는 TerrainTools의 TerrainSplineEdit이 한다. 값은 EditObjects로 바꾼다.
//
// 사용 예:
//   world.With<TerrainSplinePoint>(component.points[0], [](TerrainSplinePoint& point) noexcept {
//       return point.location;
//   });
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(EditorOnly, DisplayName = "Terrain Spline Point")
class ROCKS_TERRAIN_API TerrainSplinePoint final : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit TerrainSplinePoint(Allocator& allocator) noexcept
        : mesh(allocator), materialOverrides(allocator), rendering(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Terrain Spline",
                   Help = "Location of this point in terrain spline space.")
    Vec3d location;

    ROCKS_PROPERTY(Edit, Category = "Terrain Spline",
                   Help = "Rotation of the spline tangent and its cross section at this point.")
    Rotator<double> rotation;

    ROCKS_PROPERTY(Edit, Category = "Terrain Spline", DisplayName = "Half-Width", Min = 0.001,
                   Help = "Half-width of the spline at this point.")
    float width = 1000.0f;

    ROCKS_PROPERTY(Edit, Category = "Terrain Spline", Min = 0.01,
                   Help = "Painted width at this point as a ratio of the spline width.")
    float layerWidthRatio = 1.0f;

    ROCKS_PROPERTY(Edit, Category = "Terrain Spline", Min = 0,
                   Help = "Falloff at the sides of the spline at this point.")
    float sideFalloff = 1000.0f;

    ROCKS_PROPERTY(Edit, Category = "Terrain Spline", Min = 0, Max = 1,
                   Help = "Scale of the side falloff on the left side.")
    float leftSideFalloffFactor = 1.0f;

    ROCKS_PROPERTY(Edit, Category = "Terrain Spline", Min = 0, Max = 1,
                   Help = "Scale of the side falloff on the right side.")
    float rightSideFalloffFactor = 1.0f;

    ROCKS_PROPERTY(Edit, Category = "Terrain Spline", Min = 0, Max = 1,
                   Help = "Scale of the side falloff of the painted layer on the left side.")
    float leftSideLayerFalloffFactor = 0.5f;

    ROCKS_PROPERTY(Edit, Category = "Terrain Spline", Min = 0, Max = 1,
                   Help = "Scale of the side falloff of the painted layer on the right side.")
    float rightSideLayerFalloffFactor = 0.5f;

    ROCKS_PROPERTY(Edit, Category = "Terrain Spline", Min = 0,
                   Help = "Falloff at the start or end of the spline. Ignored if the spline "
                          "continues past this point.")
    float endFalloff = 2000.0f;

    // --- 점의 메시와, 메시에 이어진 segment들 사이의 땅(8.13.2절)

    ROCKS_PROPERTY(Edit, Category = "Terrain Deformation",
                   Help = "Name of the paint layer painted inside a control point that has a mesh. "
                          "If none, no layer is painted.")
    Name layerName;

    ROCKS_PROPERTY(Edit, Category = "Terrain Deformation", DisplayName = "Raise Terrain",
                   Help = "If the control point is above the terrain, whether to raise the terrain "
                          "up to its level. Used by control points with a mesh.")
    bool raisesTerrain = true;

    ROCKS_PROPERTY(Edit, Category = "Terrain Deformation", DisplayName = "Lower Terrain",
                   Help = "If the control point is below the terrain, whether to lower the terrain "
                          "down to its level. Used by control points with a mesh.")
    bool lowersTerrain = true;

    ROCKS_PROPERTY(Edit, Category = "Terrain Spline Meshes", DisplayName = "Mesh Vertical Offset",
                   Units = "Centimeters",
                   Help = "Vertical offset of the segment meshes at this point.")
    float meshOffset = 0.0f;

    ROCKS_PROPERTY(Edit, Category = "Terrain Spline Meshes",
                   Help = "Mesh to use on the control point.")
    SoftObjectRef<StaticMesh> mesh;

    ROCKS_PROPERTY(Edit, Advanced, Category = "Terrain Spline Meshes",
                   Help = "Materials to use instead of the ones of the mesh. An empty entry keeps "
                          "the material of the mesh.")
    Array<SoftObjectRef<MaterialBase>> materialOverrides;

    ROCKS_PROPERTY(Edit, Category = "Terrain Spline Meshes",
                   Help = "Scale of the control point mesh.")
    Vec3d meshScale = Vec3d(1.0, 1.0, 1.0);

    ROCKS_PROPERTY(Edit, Category = "Terrain Spline Meshes", FlattenStruct)
    TerrainSplineMeshSettings rendering;

    // 값의 사본이다. 메시 값은 그대로면 앞서 만든 것을 나눠 쥔다. 오류: 할당 실패.
    Result<TerrainSplinePointValues> Values() const noexcept;

    // 값을 모두 넣는다. 만든 바로 뒤처럼 편집 기록이 필요 없는 때에 쓴다. 오류(아무것도 바꾸지
    // 않는다): InvalidArgument(유한하지 않은 값, 범위 밖), 할당 실패.
    Result<void> SetValues(const TerrainSplinePointValues& values) noexcept;

    // values가 있는 점의 값이고, 필드의 범위 안이고 유한한지다.
    static bool IsValid(const TerrainSplinePointValues& values) noexcept;

private:
    ROCKS_NATIVE() mutable TerrainSplineShared<TerrainSplinePointMesh> shared_;
};

} // namespace rocks
