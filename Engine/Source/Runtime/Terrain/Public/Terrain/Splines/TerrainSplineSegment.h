#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <Terrain/Splines/TerrainSplineConnection.h>

namespace rocks {

// 지형 spline의 두 점을 잇는 곡선 하나다(Docs/Design/Terrain 8.12.2절 — UE
// ULandscapeSplineSegment). TerrainSplinesComponent::segments의 하위 객체다. 목록의 순서가 래스터의
// 순서다: 겹친 자리는 뒤의 segment가 이긴다.
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(EditorOnly, DisplayName = "Terrain Spline Segment")
class ROCKS_TERRAIN_API TerrainSplineSegment final : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit TerrainSplineSegment(Allocator&) noexcept {
    }

    ROCKS_PROPERTY(Edit, Category = "Terrain Spline", DisplayName = "Start",
                   Help = "Connection at the start of the segment.")
    TerrainSplineConnection start;

    ROCKS_PROPERTY(Edit, Category = "Terrain Spline", DisplayName = "End",
                   Help = "Connection at the end of the segment.")
    TerrainSplineConnection end;

    ROCKS_PROPERTY(Edit, Category = "Terrain Deformation",
                   Help = "Name of the paint layer the segment paints. If none, no layer is "
                          "painted.")
    Name layerName;

    ROCKS_PROPERTY(Edit, Category = "Terrain Deformation", DisplayName = "Raise Terrain",
                   Help = "If the spline is above the terrain, whether to raise the terrain up to "
                          "the level of the spline.")
    bool raisesTerrain = true;

    ROCKS_PROPERTY(Edit, Category = "Terrain Deformation", DisplayName = "Lower Terrain",
                   Help = "If the spline is below the terrain, whether to lower the terrain down "
                          "to the level of the spline.")
    bool lowersTerrain = true;
};

} // namespace rocks
