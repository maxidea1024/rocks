#pragma once

#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Meta/Annotations.h>

namespace rocks {

// 휘는 메시의 양 끝 값이다(UE FSplineMeshParams — Docs/Design/EngineRuntime 46.2절). 위치와 접선은
// 컴포넌트 local cm이고 Hermite 곡선 한 구간을 이룬다. 단면의 두 축은 진행 방향에서 본 오른쪽과
// 위쪽이다(forward가 X일 때 메시의 Y와 Z).
//
// 사용 예(10 m 곧은 도로, 끝에서 폭 두 배):
//   SplineMeshParams params;
//   params.endPos = Vec3d(1000.0, 0.0, 0.0);
//   params.startTangent = params.endTangent = Vec3d(1000.0, 0.0, 0.0);
//   params.endScale = Vec2d(2.0, 1.0);
ROCKS_STRUCT()
struct ROCKS_WORLDINTEGRATION_API SplineMeshParams {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Spline Mesh", Units = "Centimeters")
    Vec3d startPos;
    ROCKS_PROPERTY(Edit, Category = "Spline Mesh")
    Vec3d startTangent = Vec3d(100.0, 0.0, 0.0);
    // 단면의 두 축 배율이다. 음수는 그 축을 뒤집는다.
    ROCKS_PROPERTY(Edit, Advanced, Category = "Spline Mesh")
    Vec2d startScale = Vec2d(1.0, 1.0);
    // 진행 방향을 축으로 돌린 각이다(radian).
    ROCKS_PROPERTY(Edit, Advanced, Category = "Spline Mesh", Units = "Radians")
    double startRoll = 0.0;
    // 단면의 두 축으로 옮긴 양이다(cm).
    ROCKS_PROPERTY(Edit, Advanced, Category = "Spline Mesh")
    Vec2d startOffset;
    ROCKS_PROPERTY(Edit, Category = "Spline Mesh", Units = "Centimeters")
    Vec3d endPos = Vec3d(100.0, 0.0, 0.0);
    ROCKS_PROPERTY(Edit, Category = "Spline Mesh")
    Vec3d endTangent = Vec3d(100.0, 0.0, 0.0);
    ROCKS_PROPERTY(Edit, Advanced, Category = "Spline Mesh")
    Vec2d endScale = Vec2d(1.0, 1.0);
    ROCKS_PROPERTY(Edit, Advanced, Category = "Spline Mesh", Units = "Radians")
    double endRoll = 0.0;
    ROCKS_PROPERTY(Edit, Advanced, Category = "Spline Mesh")
    Vec2d endOffset;
    // Polyte cluster 상자를 키우는 배율이다(1 이상, UE NaniteClusterBoundsScale). 많이 휘어
    // cluster가 사라져 보이면 올린다.
    ROCKS_PROPERTY(Edit, Advanced, Category = "Spline Mesh", Min = 1,
                   Help = "Scale of the Polyte cluster bounds. Raise it when parts of a strongly "
                          "bent mesh disappear.")
    float polyteClusterBoundsScale = 1.0f;

    friend bool operator==(const SplineMeshParams&, const SplineMeshParams&) noexcept = default;
};

} // namespace rocks
