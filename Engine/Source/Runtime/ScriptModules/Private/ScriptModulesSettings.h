#pragma once

#include <Config/CVar.h>
#include <Config/CVarCommand.h>
#include <Core/Containers/Span.h>

namespace rocks::script_modules_detail {

// `sparks.modules.enabled`(부팅)다.
extern BootCVar<bool> EnabledVar;

// `sparks.modules.*` 콘솔 명령 전부다(대상은 ScriptModulesSubsystem).
Span<const cvar::ConsoleCommand* const> Commands() noexcept;

} // namespace rocks::script_modules_detail
