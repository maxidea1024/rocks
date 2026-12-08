#pragma once

#include <Core/Diagnostics/Log.h>

namespace rocks {

// ScriptWorld 모듈의 로그 범주다: session 묶기·풀기의 거부 사유, Start 완료 전달 실패, 남은 VM
// 요청.
inline constexpr LogCategory LogScriptWorld{"ScriptWorld"};

} // namespace rocks
