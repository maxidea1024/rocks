#pragma once

#include <Base/Types.h>
#include <Config/CVar.h>
#include <Core/Result.h>

namespace rocks {

namespace config {
class ConfigContext;
} // namespace config

// AI 모듈의 CVar다(Docs/Design/AiRuntime 15장).
namespace ai_variables {

extern CVar<bool> DrawMarksVar;
extern CVar<bool> DrawPathsVar;

// 콘솔 영역 `ai`와 위의 CVar를 등록한다. 모듈의 RegisterSettings가 부른다. 오류: 등록 오류 그대로.
ROCKS_AI_API Result<void> Register(config::ConfigContext& context) noexcept;

} // namespace ai_variables
} // namespace rocks
