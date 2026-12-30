#pragma once

#include <Localization/Loc.h>

namespace rocks {

// grass map 만들기의 진행 창과 배경 작업의 제목이다(Docs/Design/Terrain 6.8.2절, 6.8.5절).
inline constexpr TextLiteral TerrainGrassBuildTitle =
    Loc("TerrainEditor.Grass.BuildProgress", "Building Grass Maps");

} // namespace rocks
