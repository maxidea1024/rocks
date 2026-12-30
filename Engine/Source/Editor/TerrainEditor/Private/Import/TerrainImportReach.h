#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

namespace rocks {

struct TerrainBrushSpace;
struct TerrainFileSize;
struct TerrainImportPlacement;

// size의 높이 파일을 placement대로 놓으면 지형의 component에 닿는지다(Docs/Design/Terrain 8.9.8절).
// Original이 아니면 지형 전체를 바꾸므로 늘 닿는다. 할당에 실패하면 Warning을 남기고 거짓이다.
bool ReachesTerrain(const TerrainBrushSpace& space, const TerrainImportPlacement& placement,
                    const TerrainFileSize& size) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
