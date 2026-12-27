#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>

namespace rocks {

// 편집 표시가 쓰는 엔진 머티리얼이다(Docs/Design/Terrain 7.8.3절 테이블). 에셋과 파라미터 이름은
// TerrainDisplayMaterials.h에 있다.
enum class TerrainDisplayMaterial : uint8 {
    FlatColor,
    Wireframe,
    LayerDebug,
    LayerUsage,
    SelectedRegion,
    SelectedComponent,
    Mask,
    Contribution,
    Brush,
    ImageBrush,
    Count,
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
