#pragma once

#include <Core/Result.h>

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::terrain {

// 지형 콘솔 변수와 품질 묶음을 등록한다(Docs/Design/Terrain 3.8절). 영역 terrain은 렌더러 설정이
// 먼저 더했으면 그대로 쓴다. 모듈 수명 객체의 RegisterSettings가 부른다.
ROCKS_TERRAIN_API Result<void>
RegisterTerrainConsoleSettings(config::ConfigContext& context) noexcept;

} // namespace rocks::terrain
