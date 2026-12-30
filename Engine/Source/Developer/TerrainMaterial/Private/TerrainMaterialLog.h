#pragma once

#include <Core/Diagnostics/LogCategory.h>

namespace rocks {

// 지형 머티리얼 모듈의 로그 카테고리다(Docs/Design/Terrain 14.7.1절 — 구멍을 뚫을 수 없는 조합).
inline constexpr LogCategory LogTerrainMaterial{"TerrainMaterial"};

} // namespace rocks
