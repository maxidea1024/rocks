#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Math/Color.h>
#include <Core/Optional.h>
#include <Localization/Text.h>
#include <Terrain/Layers/TerrainLayerBlendMethod.h>

namespace rocks {

struct TerrainLayerEntry;

// Target Layers의 줄이 보이는 글과 색이다(Docs/Design/Terrain 8.10.5절).

// 구멍의 이름이다.
Text TerrainVisibilityLayerText() noexcept;

Text TerrainBlendMethodText(TerrainLayerBlendMethod method) noexcept;

// 줄의 섞기 방식 글이다. 이름 있는 섞기 묶음이면 묶음 이름을 덧붙인다. layer info가 없으면 빈
// 글이다.
Text TerrainLayerBlendText(const TerrainLayerEntry& entry) noexcept;

// 그림의 툴팁이다: 이름, 섞기 방식, 섞기 묶음. layer info가 없으면 빈 글이다.
Text TerrainLayerToolTip(const TerrainLayerEntry& entry) noexcept;

// 섞기 묶음의 색이다. 방식과 묶음 이름으로 정하므로 늘 같다. 섞지 않는 layer면 비어 있다.
Optional<LinearColor> TerrainLayerGroupColor(const TerrainLayerEntry& entry) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
