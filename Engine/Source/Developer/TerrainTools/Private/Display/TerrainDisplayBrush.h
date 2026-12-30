#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>

namespace rocks::terrain {

// component의 표시가 보이는 붓이다(Docs/Design/Terrain 7.8.3절). 값이 다르면 머티리얼이 다르다.
enum class TerrainDisplayBrush : uint8 {
    None,
    // 원형 붓이다(M_TerrainBrush). 움직이면 머티리얼의 값만 바뀐다.
    Circle,
    // 그림이 있는 원형 붓이다(M_TerrainImageBrush). Circle과 같다.
    Image,
    // component 붓이다(M_TerrainSelectedComponent).
    Components,
    // 칠할 수 없는 component 붓이다.
    RefusedComponents
};

} // namespace rocks::terrain

#endif // ROCKS_WITH_EDITOR_DATA
