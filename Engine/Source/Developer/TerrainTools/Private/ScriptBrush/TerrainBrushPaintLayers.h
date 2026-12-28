#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Text/StringView.h>
#include <Object/AssetId.h>

namespace rocks {

class TerrainInfo;
class World;

// 스크립트 brush가 이름으로 고른 칠 layer의 정의 에셋이다(Docs/Design/Terrain 18.4절). 지형에 그
// 이름이 없으면 null이다.
//
// 사용 예:
//   const AssetId layer = FindTerrainBrushPaintLayer(world, info, "Rock");
ROCKS_TERRAINTOOLS_API AssetId FindTerrainBrushPaintLayer(World& world, const TerrainInfo& info,
                                                          StringView name) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
