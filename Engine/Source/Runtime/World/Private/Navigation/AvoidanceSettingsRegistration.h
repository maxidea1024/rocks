#pragma once

#include <Core/Result.h>

namespace rocks {

namespace config {
class ConfigContext;
} // namespace config

// 회피 설정 struct(AvoidanceSettings)와 CVar ai.avoidance.enabled를 등록한다(Docs/Design/AiRuntime
// 10.7절 — World 모듈 RegisterSettings가 부른다). 오류: 등록 오류 그대로.
Result<void> RegisterAvoidanceSettings(config::ConfigContext& context) noexcept;

} // namespace rocks
