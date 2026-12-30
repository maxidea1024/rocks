#include "AiVariables.h"

#include <Base/Compiler.h>
#include <Base/NumericLimits.h>
#include <Config/ConfigContext.h>

namespace rocks::ai_variables {

namespace {

// 디버그 그리기가 빠지는 빌드에서는 볼 화면이 없으므로 남기지 않는다.
constexpr int32 DefaultRecordedQueries = ROCKS_DEBUG_DRAWING ? 1024 : 0;

} // namespace

constinit CVar<bool> DrawMarksVar =
    cvar::Var("ai.debugger.draw_marks", true)
        .Help("Marks every pawn above its head while the AI debugger category is on.");

constinit CVar<bool> DrawPathsVar =
    cvar::Var("ai.debugger.draw_paths", false)
        .Help("Draws the path of the debugged pawn while the AI debugger category is on.");

constinit CVar<int32> RecordedQueriesVar =
    cvar::Var("ai.eqs.recorded_queries", DefaultRecordedQueries)
        .Help("Finished EQS queries kept for the gameplay debugger. 0 keeps none.")
        .Range(0, NumericLimits<int32>::Max());

Result<void> Register(config::ConfigContext& context) noexcept {
    // World 모듈도 이 영역을 쓴다. 먼저 등록한 쪽의 것을 그대로 쓴다.
    if (auto region = context.RegisterConsoleRegion("ai");
        !region && region.Error() != ErrorCode::AlreadyExists) {
        return region;
    }

    return context.Register(DrawMarksVar, DrawPathsVar, RecordedQueriesVar);
}

} // namespace rocks::ai_variables
