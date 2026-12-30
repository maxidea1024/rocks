#pragma once

#include <Core/Diagnostics/Log.h>

namespace rocks {

// ScriptGame 모듈의 로그 범주다(Docs/Design/ScriptRuntime/34-EI6e.ko.md e-D10): 프로그램 읽기·
// 없음, 모듈 추가 거부, reload 요청 거부, session 풀기·닫기 실패.
inline constexpr LogCategory LogScriptGame{"ScriptGame"};

} // namespace rocks
