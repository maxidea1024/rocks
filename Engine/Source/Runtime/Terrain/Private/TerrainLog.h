#pragma once

#include <Core/Diagnostics/Log.h>

namespace rocks::terrain {

// Terrain 모듈 로그 범주다(LoggingSystem — 문구는 영어).
// - LogTerrain: 설정·데이터 거부와 실패 원인.
inline constexpr LogCategory LogTerrain{"Terrain"};

} // namespace rocks::terrain
