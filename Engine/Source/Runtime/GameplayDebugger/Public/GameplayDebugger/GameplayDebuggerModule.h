#pragma once

#include <Core/Result.h>

namespace rocks {

class ModuleRegistration;

// GameplayDebugger 모듈의 리플렉션 타입을 등록한다. 엔진은 모듈 로더가 등록하므로 도구와 시험만
// 직접 부른다. 오류: 등록 오류 그대로.
ROCKS_GAMEPLAYDEBUGGER_API Result<void>
RegisterGameplayDebuggerTypes(ModuleRegistration& registration) noexcept;

} // namespace rocks
