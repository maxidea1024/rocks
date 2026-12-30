#pragma once

#include <Core/Diagnostics/Log.h>

namespace rocks {

// ScriptAudio 모듈의 로그 범주다: bridge install 거부, 재생 실패 원인, 계약 위반 인자.
inline constexpr LogCategory LogScriptAudio{"ScriptAudio"};

} // namespace rocks
