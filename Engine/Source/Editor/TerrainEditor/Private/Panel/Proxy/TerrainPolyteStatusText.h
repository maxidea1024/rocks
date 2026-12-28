#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Localization/Text.h>

namespace rocks {

struct TerrainPolyteGroupCounts;

// "Polyte" 범주의 상태 줄이다(Docs/Design/Terrain 16.7절): 그릴 수 있는 묶음 수와 전체 수, 이어서
// 0이 아닌 상태마다의 수. 묶음이 없으면 빈 글이다. 모두 구멍인 묶음은 그릴 것이 없으므로 전체 수에
// 넣지 않는다.
//
// 예: "Ready 12 of 16, 3 need a save, 1 loading".
Text TerrainPolyteStatusText(const TerrainPolyteGroupCounts& counts) noexcept;

// 상태마다의 뜻을 적은 툴팁이다.
Text TerrainPolyteStatusToolTip() noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
