#include "ScriptGameSettings.h"

#include <Config/ConfigContext.h>
#include <ScriptGame/ScriptGameSubsystem.h>

// `script.*` 설정 정의와 등록이다(Docs/Design/ScriptRuntime/34-EI6e.ko.md e-D5).
namespace rocks {

namespace script_game_detail {

constinit BootCVar<String> ProgramFileVar =
    cvar::Boot("script.program_file", "")
        .Help("Sparks program list (Program.sparkprogram.json written by 'sparks build "
              "--program'). Empty means <executable folder>/../Sparks/Program.sparkprogram.json, "
              "and without a list there the game uses the program in the cooked content, if any. "
              "A release build reads only the cooked content and refuses this setting. Fixed "
              "after startup.");

} // namespace script_game_detail

Result<void> RegisterScriptGameSettings(config::ConfigContext& context) noexcept {
    // 콘솔 이름 영역 `script`를 더한다(기본 표에 없다 — EngineAssets의 `asset`과 같은 방식).
    if (auto region = context.RegisterConsoleRegion("script");
        !region && region.Error() != ErrorCode::AlreadyExists) {
        return region;
    }

    return context.Register(script_game_detail::ProgramFileVar);
}

} // namespace rocks
