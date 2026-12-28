#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>

namespace rocks {

// 칠하기의 프로젝트 설정 값이다(Docs/Design/Terrain 8.10.2절 — TerrainSettings).
struct TerrainPaintRules {
    // 도구 세기에 주는 지수다(TerrainSettings::paintStrengthGamma).
    float strengthGamma = 2.2f;
    // 누른 직후에는 천천히 진해진다(TerrainSettings::disablePaintingStartupSlowdown의 반대).
    bool slowsStart = false;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
