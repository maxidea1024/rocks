#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <Terrain/Splines/TerrainSplineConnection.h>
#include <Terrain/Splines/TerrainSplineMeshSettings.h>
#include <Terrain/Splines/TerrainSplineSegmentMesh.h>
#include <Terrain/Splines/TerrainSplineSegmentMeshes.h>
#include <Terrain/Splines/TerrainSplineShared.h>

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
    explicit TerrainSplineSegment(Allocator& allocator) noexcept
        : meshes(allocator), rendering(allocator) {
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

    // 여럿이면 자리마다 하나를 고른다. 바뀌면 갱신이 메시 컴포넌트를 다시 만든다(8.13.6절).
    ROCKS_PROPERTY(Edit, Category = "Terrain Spline Meshes", DisplayName = "Spline Meshes",
                   Help = "Meshes to repeat along the segment. If there is more than one, each "
                          "place picks one at random.")
    Array<TerrainSplineSegmentMesh> meshes;

    // 만들 때 객체 이름에서 정한다.
    ROCKS_PROPERTY(Edit, Advanced, Category = "Terrain Spline Meshes",
                   Help = "Seed for choosing which of the spline meshes to use at each place.")
    int32 randomSeed = 0;

    ROCKS_PROPERTY(Edit, Category = "Terrain Spline Meshes", FlattenStruct)
    TerrainSplineMeshSettings rendering;

    // meshes와 rendering의 공유하는 사본이다. 값이 그대로면 앞서 만든 것을 다시 준다. 오류: 할당
    // 실패.
    Result<TerrainSplineShared<TerrainSplineSegmentMeshes>> ShareMeshes() const noexcept;

private:
    ROCKS_NATIVE() mutable TerrainSplineShared<TerrainSplineSegmentMeshes> shared_;
};

} // namespace rocks
