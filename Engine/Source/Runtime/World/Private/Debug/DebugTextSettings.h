#pragma once

#include <Core/Result.h>

namespace rocks {

namespace config {
class ConfigContext;
} // namespace config

// CVar world.debug_text.max_per_actor를 등록한다(Docs/Design/EngineRuntime 45.2절 — World 모듈
// RegisterSettings가 부른다). 오류: 등록 오류 그대로.
ROCKS_WORLD_API Result<void> RegisterDebugTextSettings(config::ConfigContext& context) noexcept;

} // namespace rocks
