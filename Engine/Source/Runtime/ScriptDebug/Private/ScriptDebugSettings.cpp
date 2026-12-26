#include "ScriptDebugSettings.h"

#include <Config/ConfigContext.h>
#include <ScriptDebug/ScriptDebugSubsystem.h>

namespace rocks {

namespace script_debug_detail {

constinit BootCVar<bool> DebugVar =
    cvar::Boot("script.debug", false)
        .Help("Accept a script debugger ('sparks dap' or an editor extension) in this game. The "
              "editor always accepts one. Fixed after startup.");

constinit BootCVar<bool> DebugWaitVar =
    cvar::Boot("script.debug_wait", false)
        .Help("Wait before the first level starts until a script debugger has attached and set "
              "its breakpoints. Needs script.debug in a game. Fixed after startup.");

} // namespace script_debug_detail

Result<void> RegisterScriptDebugSettings(config::ConfigContext& context) noexcept {
    // 이름 영역은 ScriptGame과 함께 쓴다.
    if (auto region = context.RegisterConsoleRegion("script");
        !region && region.Error() != ErrorCode::AlreadyExists) {
        return region;
    }

    if (auto registered = context.Register(script_debug_detail::DebugVar); !registered) {
        return registered;
    }

    return context.Register(script_debug_detail::DebugWaitVar);
}

} // namespace rocks
