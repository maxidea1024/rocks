#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Material/MaterialBase.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>
#include <WorldIntegration/Components/SplineMeshAxis.h>

namespace rocks {

// segment를 따라 이어 놓는 메시 하나의 설정이다(Docs/Design/Terrain 8.13.2절 — UE
// FLandscapeSplineMeshEntry). TerrainSplineSegment::meshes의 원소다. 여럿이면 자리마다 하나를
// 난수로 고른다(TerrainSplineSegment::randomSeed).
//
// 사용 예:
//   TerrainSplineSegmentMesh road(allocator);
//   (void)road.mesh.TryAssign(roadMeshId, StringView());
//   road.keepsHeight = true;                              // 길 폭이 바뀌어도 두께는 그대로다
ROCKS_STRUCT()
struct TerrainSplineSegmentMesh {
    ROCKS_GENERATED_BODY()

    explicit TerrainSplineSegmentMesh(Allocator& allocator) noexcept
        : mesh(allocator), materialOverrides(allocator) {
    }

    // 메시가 있고, 앞 축과 위 축이 다르고, 0에 가까운 배율이 없는지다. 아니면 이 항목은 쓰지
    // 않는다(UE FLandscapeSplineMeshEntry::IsValid).
    bool IsUsable() const noexcept {
        constexpr double MinScale = 1.0e-4;
        return !mesh.IsNull() && forwardAxis != upAxis && IsFinite() &&
               math::Abs(scale.x) > MinScale && math::Abs(scale.y) > MinScale &&
               math::Abs(scale.z) > MinScale;
    }

    // 수들이 모두 유한한지다.
    bool IsFinite() const noexcept {
        return scale.IsFinite() && centerAdjust.IsFinite();
    }

    ROCKS_PROPERTY(Edit, Category = "Terrain Spline Mesh",
                   Help = "Mesh to repeat along the segment.")
    SoftObjectRef<StaticMesh> mesh;

    ROCKS_PROPERTY(Edit, Advanced, Category = "Terrain Spline Mesh",
                   Help = "Materials to use instead of the ones of the mesh. An empty entry keeps "
                          "the material of the mesh.")
    Array<SoftObjectRef<MaterialBase>> materialOverrides;

    ROCKS_PROPERTY(Edit, Category = "Terrain Spline Mesh", DisplayName = "Center Horizontally",
                   Help = "Whether to center the mesh horizontally on the spline.")
    bool centersHorizontally = true;

    // 메시 배율을 곱하기 전의 거리(cm)다.
    ROCKS_PROPERTY(Edit, Advanced, Category = "Terrain Spline Mesh",
                   Help = "Moves the mesh across the spline: sideways and up, in the space of the "
                          "mesh before it is scaled.")
    Vec2d centerAdjust;

    ROCKS_PROPERTY(Edit, Category = "Terrain Spline Mesh", DisplayName = "Scale to Width",
                   Help = "Whether to scale the mesh to fit the width of the spline.")
    bool scalesToWidth = true;

    ROCKS_PROPERTY(Edit, Category = "Terrain Spline Mesh", DisplayName = "No Z Scaling",
                   EnableIf = "scalesToWidth",
                   Help = "Whether to keep the height of the mesh when it is scaled to the width "
                          "of the spline.")
    bool keepsHeight = false;

    ROCKS_PROPERTY(Edit, Category = "Terrain Spline Mesh",
                   Help = "Scale of the mesh, in the space of the mesh. A negative scale along "
                          "the forward axis turns the mesh around.")
    Vec3d scale = Vec3d(1.0, 1.0, 1.0);

    ROCKS_PROPERTY(Edit, Category = "Terrain Spline Mesh",
                   Help = "Axis of the mesh that follows the spline.")
    SplineMeshAxis forwardAxis = SplineMeshAxis::X;

    ROCKS_PROPERTY(Edit, Category = "Terrain Spline Mesh",
                   Help = "Axis of the mesh that points up. It must differ from the forward axis.")
    SplineMeshAxis upAxis = SplineMeshAxis::Z;
};

} // namespace rocks
