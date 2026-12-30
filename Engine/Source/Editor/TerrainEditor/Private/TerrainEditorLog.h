#pragma once

#include <Core/Diagnostics/LogCategory.h>

namespace rocks {

// 지형 에디터 모듈의 로그 카테고리다(Docs/Design/Terrain 5.7절 TN2d4 — 기록 단계·sink의 거부와
// 건너뛰기).
inline constexpr LogCategory LogTerrainEditor{"TerrainEditor"};

} // namespace rocks
