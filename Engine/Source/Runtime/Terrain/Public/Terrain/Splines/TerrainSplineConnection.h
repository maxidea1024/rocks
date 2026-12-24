#pragma once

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
};

} // namespace rocks
