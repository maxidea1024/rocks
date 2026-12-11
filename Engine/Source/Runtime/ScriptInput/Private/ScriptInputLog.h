#pragma once

#include <Core/Diagnostics/Log.h>

namespace rocks {

// ScriptInput 모듈의 로그 범주다: bridge install 거부, `InputAction.Value`의 계약 위반 수신자.
inline constexpr LogCategory LogScriptInput{"ScriptInput"};

} // namespace rocks
