#pragma once

#include <Core/Diagnostics/Log.h>

namespace rocks {

// ScriptSave 모듈의 로그 범주다: bridge install 거부, 실패한 요청의 원인, 계약 위반 인자.
inline constexpr LogCategory LogScriptSave{"ScriptSave"};

} // namespace rocks
