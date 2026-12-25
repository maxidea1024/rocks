#include "AiVariables.h"

#include <Config/ConfigContext.h>

namespace rocks::ai_variables {

constinit CVar<bool> DrawMarksVar =
    cvar::Var("ai.debugger.draw_marks", true)
        .Help("Marks every pawn above its head while the AI debugger category is on.");

constinit CVar<bool> DrawPathsVar =
    cvar::Var("ai.debugger.draw_paths", false)
        .Help("Draws the path of the debugged pawn while the AI debugger category is on.");

Result<void> Register(config::ConfigContext& context) noexcept {
    // World 모듈도 이 영역을 쓴다. 먼저 등록한 쪽의 것을 그대로 쓴다.
    if (auto region = context.RegisterConsoleRegion("ai");
        !region && region.Error() != ErrorCode::AlreadyExists) {
        return region;
    }

    return context.Register(DrawMarksVar, DrawPathsVar);
}

} // namespace rocks::ai_variables
