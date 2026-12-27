#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Math/Rect.h>
#include <Core/Math/Vector2.h>
#include <Core/Result.h>

namespace rocks {

class TerrainGridReader;
class TerrainWorldEdit;
struct TerrainHeightGrid;

// 도구 격자를 채운다(Docs/Design/Terrain 8.9.2절).

// rect(max는 들지 않는다)를 읽어 grid를 채운다. component가 없는 칸은 이웃 칸의 값을 이어 받는다
// (UE CalcMissingValues). 이웃도 없으면 reader.Background()다. 결과는
// component가 없는 정점이 있었는지다. 오류: 빈 rect는 InvalidArgument, 할당 실패, reader의 오류.
//
// 사용 예:
//   TerrainHeightGrid grid;
//   auto hasGaps = ReadTerrainGrid(edit, reader, rect, grid);
Result<bool> ReadTerrainGrid(const TerrainWorldEdit& edit, const TerrainGridReader& reader,
                             const IntRect& rect, TerrainHeightGrid& grid) noexcept;

// position을 둘러싼 네 정점을 읽는다. 자리가 빈 칸과의 경계 위면 component가 있는 쪽 칸을 쓴다.
// 결과는 읽었는지다. 지형(extent, max는 들지 않는다) 밖이거나 칸이 비었으면 거짓이다. 오류는 위와
// 같다.
//
// 사용 예(누른 자리의 값):
//   auto found = ReadTerrainGridCorners(reader, space.extent, position, corners);
//   if (found && found.Value()) {
//       target = TerrainFlattenTarget::FromVertices(corners, position, false);
//   }
Result<bool> ReadTerrainGridCorners(const TerrainGridReader& reader, const IntRect& extent,
                                    const Vec2d& position, TerrainHeightGrid& corners) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
