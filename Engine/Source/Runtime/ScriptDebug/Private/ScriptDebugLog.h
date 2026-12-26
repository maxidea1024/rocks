#pragma once

#include <Core/Diagnostics/Log.h>

namespace rocks {

// ScriptDebug 모듈의 로그 범주다: 디버거 연결과 해제, 붙지 못함, 보내지 못한 메시지.
inline constexpr LogCategory LogScriptDebug{"ScriptDebug"};

} // namespace rocks
