#pragma once

#include <Core/Result.h>

namespace rocks {

namespace config {
class ConfigContext;
} // namespace config

namespace detail {

class DebuggerConsole;

// 콘솔 명령 game.debugger.*를 등록한다(Docs/Design/GameplayDebugger 3.6절). 모듈의
// RegisterSettings가 부르고 시험도 부른다. 오류: 등록 오류 그대로.
ROCKS_GAMEPLAYDEBUGGER_API Result<void>
RegisterDebuggerCommands(config::ConfigContext& context) noexcept;

// 명령이 console을 다루게 한다. 앞에 묶은 것이 있으면 바뀐다. console이 사라지기 전에
// UnbindDebuggerCommands를 부른다. 오류: 등록하지 않은 문맥이면 NotFound.
ROCKS_GAMEPLAYDEBUGGER_API Result<void> BindDebuggerCommands(config::ConfigContext& context,
                                                             DebuggerConsole& console) noexcept;

// 명령이 console을 놓는다. 다른 것이 묶여 있으면 그대로 둔다.
ROCKS_GAMEPLAYDEBUGGER_API void UnbindDebuggerCommands(config::ConfigContext& context,
                                                       DebuggerConsole& console) noexcept;

} // namespace detail
} // namespace rocks
