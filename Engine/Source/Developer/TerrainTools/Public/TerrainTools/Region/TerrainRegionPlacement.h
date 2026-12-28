#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Math/Rect.h>
#include <Core/Result.h>
#include <TerrainTools/Region/TerrainRegionBox.h>

namespace rocks {

class TerrainInfo;
class World;
struct TerrainBrushSpace;

// 영역 상자를 놓는 규칙이다(Docs/Design/Terrain 8.9.7절 — UE LandscapeGizmoActor.cpp:589–795).
//
// 사용 예(고른 곳에 맞추기):
//   auto vertices = TerrainRegionPlacement::SelectedVertices(*info);
//   if (vertices && !vertices.Value().IsEmpty()) {
//       auto box = TerrainRegionPlacement::Fit(world, terrainGuid, layerGuid, vertices.Value());
//   }
struct ROCKS_TERRAINTOOLS_API TerrainRegionPlacement {
    // 처음 놓는 자리다: 지형 가운데의 component 하나만큼의 정점(max는 들지 않는다).
    static IntRect DefaultVertices(const TerrainBrushSpace& space) noexcept;

    // 선택 영역이 있는 정점의 사각형(max는 들지 않는다)이다. 영역이 비었으면 고른 component들의
    // 사각형이고, 그것도 없으면 비어 있다. 오류: 할당 실패.
    static Result<IntRect> SelectedVertices(const TerrainInfo& info) noexcept;

    // vertices(max는 들지 않는다)를 덮는 돌지 않은 상자다. 샘플 하나가 정점 하나가 되므로 복사가
    // 값을 바꾸지 않는다. 높이는 layerGuid의 그 자리 최소와 최대에 로컬 3씩 더한 것이다. 오류:
    // 빈 사각형과 없는 layer InvalidArgument, 지형이나 그 자리의 component가 없으면 NotFound,
    // 할당 실패, 읽기의 오류. 게임 스레드 전용이다.
    static Result<TerrainRegionBox> Fit(World& world, const Guid& terrainGuid,
                                        const Guid& layerGuid, const IntRect& vertices) noexcept;

    // 회전을 90도에, 상자의 첫 샘플을 지형의 interval 정점 간격에 맞춘다. 높이는 그대로다.
    // interval이 1이면 샘플이 정점에, component의 quad 수면 상자의 모서리가 component의 경계에
    // 놓인다. 오류: 1보다 작은 interval이나 유효하지 않은 상자는 InvalidArgument.
    static Result<TerrainRegionBox> Snap(const TerrainRegionBox& box,
                                         const TerrainBrushSpace& space, int32 interval) noexcept;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
