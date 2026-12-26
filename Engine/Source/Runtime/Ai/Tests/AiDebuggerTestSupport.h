#pragma once

#include "../../GameplayDebugger/Tests/DebuggerPanel.h"
#include "../Private/Debugger/AiDebuggerCategories.h"
#include "BtMoveTestSupport.h"

// 게임플레이 디버거 AI 항목의 시험 공용 도우미다(Docs/Design/AiRuntime 15.10절).
namespace rocks::test::ai_debugger_test {

using gameplay_debugger_test::NameOf;
using gameplay_debugger_test::ReadLine;

// AI 모듈의 항목 하나와 그 보고서다.
struct DebuggerPanel : gameplay_debugger_test::DebuggerPanel {
    explicit DebuggerPanel(StringView name) noexcept
        : gameplay_debugger_test::DebuggerPanel(detail::AiDebuggerCategories(), name) {
    }
};

} // namespace rocks::test::ai_debugger_test
