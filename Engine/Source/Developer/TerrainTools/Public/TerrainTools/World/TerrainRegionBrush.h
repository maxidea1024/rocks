#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <TerrainTools/Brush/TerrainBrushPosition.h>
#include <TerrainTools/World/TerrainRegionChange.h>

namespace rocks {

class World;
struct TerrainSculptValues;
struct TerrainStrokeBrush;

// 선택 영역(TerrainSelection의 mask)을 붓으로 한 번 칠한 값을 만든다(Docs/Design/Terrain 8.9.6절 —
// UE FLandscapeToolMask). 정점마다 붓 값 × values.strength를 더하고, 마지막 자리의 isInverted가
// 참이면 뺀다. component가 없는 정점은 그대로다. values의 usesRegion은 보지 않는다.
//
// 선택은 바꾸지 않는다. 부르는 쪽이 undo 값을 잡은 뒤 쓴다.
//
// 사용 예:
//   TerrainRegionChange change;
//   if (EvaluateTerrainRegion(world, guid, values, brush, positions, change) && !change.IsEmpty())
//   {
//       const IntVec2 last(change.rect.max.x - 1, change.rect.max.y - 1);
//       (void)selection->WriteRegion(change.rect.min, last, change.values.View());
//   }
//
// 오류(change는 빈다): 유효하지 않은 설정, 자리, 붓 InvalidArgument, 지형이 없으면 NotFound, 할당
// 실패 OutOfMemory. 게임 스레드 전용이다.
ROCKS_TERRAINTOOLS_API Result<void>
EvaluateTerrainRegion(World& world, const Guid& terrainGuid, const TerrainSculptValues& values,
                      const TerrainStrokeBrush& brush, Span<const TerrainBrushPosition> positions,
                      TerrainRegionChange& change) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
