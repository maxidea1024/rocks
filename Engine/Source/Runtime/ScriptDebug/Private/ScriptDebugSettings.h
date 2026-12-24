#pragma once

#include <Config/CVar.h>

namespace rocks::script_debug_detail {

// `script.debug` — 이 게임이 디버거를 받는지다(부팅 값).
extern BootCVar<bool> DebugVar;
// `script.debug_wait` — 디버거가 붙을 때까지 시작을 늦추는지다(부팅 값).
extern BootCVar<bool> DebugWaitVar;

} // namespace rocks::script_debug_detail
