#pragma once

#include <Core/Diagnostics/Log.h>

namespace rocks {

// ScriptRendering 모듈의 로그 범주다: bridge install 거부, 하지 못한 부름의 원인, 계약 위반 인자.
inline constexpr LogCategory LogScriptRendering{"ScriptRendering"};

} // namespace rocks
