#pragma once

#include "TerrainDisplayComponentFacts.h"

#include <Base/Types.h>
#include <TerrainTools/Display/TerrainBrushDisplay.h>

namespace sandbox {

// 편집 표시 장면 전체에 넣은 값이다. 지형은 평평하고, component는 행 우선(Y 바깥)이다.
struct TerrainDisplayFacts {
    static constexpr rocks::int32 ComponentQuads = 15;
    static constexpr rocks::int32 ComponentsPerSide = 3;
    static constexpr rocks::int32 SideQuads = ComponentQuads * ComponentsPerSide;
    static constexpr rocks::usize ComponentCount = 9;

    TerrainDisplayComponentFacts components[ComponentCount];
    // Brush, BrushHard, BrushAlpha, BrushPattern 화면의 붓이다.
    rocks::TerrainBrushDisplay softBrush;
    rocks::TerrainBrushDisplay hardBrush;
    rocks::TerrainBrushDisplay alphaBrush;
    rocks::TerrainBrushDisplay patternBrush;
};

} // namespace sandbox
