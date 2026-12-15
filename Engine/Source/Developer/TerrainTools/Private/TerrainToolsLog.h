#pragma once

#include <Core/Diagnostics/LogCategory.h>

namespace rocks {

// 지형 도구 모듈의 로그 카테고리다(Docs/Design/Terrain 2.3절 — 겹친 정점 맞춤의 Error 로그).
inline constexpr LogCategory LogTerrainTools{"TerrainTools"};

} // namespace rocks
