#pragma once

#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <Terrain/Splines/TerrainSplinePoint.h>

namespace rocks {

// segment의 한쪽 끝이다(Docs/Design/Terrain 8.12.2절 — UE FLandscapeSplineSegmentConnection).
ROCKS_STRUCT()
struct TerrainSplineConnection {
    ROCKS_GENERATED_BODY()

    // 이어진 점이다. 같은 TerrainSplinesComponent의 점이다.
    ROCKS_PROPERTY()
    ObjectRef<TerrainSplinePoint> point;

    // 점의 앞쪽으로 뻗는 접선의 길이다. 음수면 뒤쪽이다.
    ROCKS_PROPERTY(Edit, Category = "Terrain Spline", DisplayName = "Tangent Length",
                   Help = "Tangent length of the connection. Negative values leave the point "
                          "backwards.")
    float tangentLength = 0.0f;

    // 붙는 점 메시의 socket이다. 비면 점의 자리다(8.13.2절).
    ROCKS_PROPERTY(Edit, Category = "Terrain Spline",
                   Help = "Socket on the control point mesh that the segment connects to.")
    Name socketName;

    // 그 socket의 메시 좌표 자리와 회전이다. 메시 에셋에서 옮겨 적는다(TerrainSplineSocket).
    ROCKS_PROPERTY()
    Vec3d socketLocation;

    ROCKS_PROPERTY()
    Rotator<double> socketRotation;
};

} // namespace rocks
