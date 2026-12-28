#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector2.h>
#include <Core/Result.h>

namespace rocks {

// component 붓을 from에서 to까지 곧게 끌 때 붓이 덮는 칸 전부다(Docs/Design/Terrain 7.9.4절). 끝
// 자리 둘을 포함한다. 포인터를 빨리 움직여도 칸을 건너뛰지 않는다. keys를 먼저 비우고, 겹치지 않게
// 지나간 순서로 담는다. 한 자리의 칸은 행 우선이다.
//
// 자리를 띄엄띄엄 찍지 않고, 붓 칸(TerrainComponentBrushKeys)이 바뀌는 자리를 계산해서 그 사이마다
// 한 번씩 본다. 칸 모서리의 한 점만 지나는 선분은 그 점에서만 닿는 칸을 넣지 않는다.
//
// 자리는 지형 좌표(quad)다. 오류(keys는 비어 있다): 붓 칸을 구할 수 없는 자리나 크기, 칸 경계를
// TerrainComponentStrokeMaxCrossings번 넘게 지나는 선분은 InvalidArgument, 할당 실패는
// OutOfMemory다.
//
// 사용 예:
//   Array<IntVec2> keys(TerrainAllocator());
//   auto covered = TerrainComponentStrokeKeys(last, now, info.componentSizeQuads, brushSize, keys);
//   if (covered) { (void)AddTerrainComponents(world, terrain, keys.View(), sink, added); }
ROCKS_TERRAINTOOLS_API Result<void> TerrainComponentStrokeKeys(const Vec2d& from, const Vec2d& to,
                                                               int32 componentSizeQuads, int32 size,
                                                               Array<IntVec2>& keys) noexcept;

// 선분 하나가 지날 수 있는 칸 경계 수의 상한이다(지형 한 변의 최대 component 수보다 훨씬 크다).
inline constexpr int64 TerrainComponentStrokeMaxCrossings = 65536;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
