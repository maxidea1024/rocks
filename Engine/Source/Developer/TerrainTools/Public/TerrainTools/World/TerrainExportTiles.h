#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <TerrainTools/World/TerrainExportTile.h>
#include <TerrainTools/World/TerrainRegionGrid.h>

namespace rocks {

// 지형을 region 격자의 칸마다 파일 하나로 내보낼 때의 사각형과
// 이름이다(Docs/Design/Terrain 9.8.6절). 쓴 파일들은 타일 가져오기(TerrainFileTiles)가 겹침이나
// 빈틈 없이 하나로 붙인다.
//
// 사용 예:
//   Array<TerrainExportTile> tiles(allocator);
//   auto split = TerrainExportTiles::Split(extent, grid, componentSizeQuads, tiles);
//   for (const TerrainExportTile& tile : tiles) {
//       auto named = TerrainExportTiles::MakePath("Maps/Alps.png", tile.position, path);
//       ... Maps/Alps_x0_y0.png에 tile.vertices를 쓴다 ...
//   }
struct ROCKS_TERRAINTOOLS_API TerrainExportTiles {
    // extent(TerrainImageReader::Extent)를 나눠 행 우선으로 tiles에 담는다(먼저 비운다). 이웃과
    // 함께 갖는 마지막 줄과 칸은 이웃 타일에만 있고, 오른쪽과 아래쪽 끝의 타일은 마지막 줄까지
    // 갖는다. component가 없는 칸도 담는다. region이 없는 격자면 전체가 타일 하나다. 오류: 비었거나
    // component의 경계에 맞지 않는 extent와 쓸 수 없는 격자나 quad 수 InvalidArgument, 할당 실패
    // OutOfMemory.
    static Result<void> Split(const IntRect& extent, const TerrainRegionGrid& grid,
                              int32 componentSizeQuads, Array<TerrainExportTile>& tiles) noexcept;

    // file의 타일 이름을 path에 준다: `Alps.png` → `Alps_x2_y0.png`. file은 path의 것이 아니어야
    // 한다. 오류: 경로가 아니면 그 오류, 할당 실패 OutOfMemory.
    static Result<void> MakePath(StringView file, IntVec2 position, String& path) noexcept;

    // file의 타일을 모두 가리키는 이름을 path에 준다(TerrainFileTiles): `Alps.png` →
    // `Alps_x<x>_y<y>.png`. 나머지는 MakePath와 같다.
    static Result<void> MakePattern(StringView file, String& path) noexcept;

    // file의 이름이 타일 하나의 것이면 그 끝을 뗀다: `Alps_x2_y0.png` → `Alps.png`(UE
    // FormatFilename). 쓴 타일을 골라 다시 내보낼 때 쓴다. 아니거나 나눌 수 없는 경로면
    // 그대로 복사한다. 오류: 할당 실패 OutOfMemory.
    static Result<void> RemovePosition(StringView file, String& out) noexcept;
};

} // namespace rocks
