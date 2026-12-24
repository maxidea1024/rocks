#pragma once

#include "CodeEditPlan.h"

#include <Core/Result.h>
#include <ToolElements/Code/CodeIndentStyle.h>

namespace rocks::ui {

class CodeDocument;
class CodeHighlighter;

// 들여쓰기 규칙이다(Docs/Design/UiToolkit 53.13.5절 — UE SPCGCodeEditorTextBox OnTextKeyChar·
// HandleAutoIndent). 오류는 모두 할당 실패뿐이다.

// caret 자리에서 다음 탭 자리까지 채운다. 고른 글은 바꾼다.
Result<void> PlanTab(const CodeDocument& document, const CodeSelection& selection,
                     const CodeIndentStyle& style, CodeEditPlan& plan) noexcept;

// 고른 줄(없으면 caret 줄)을 한 단계 들이거나(increase) 내어 쓴다. 탭 자리에 맞지 않던 줄은 먼저
// 맞는 자리로 간다.
Result<void> PlanIndentLines(const CodeDocument& document, const CodeSelection& selection,
                             const CodeIndentStyle& style, bool increase,
                             CodeEditPlan& plan) noexcept;

// 줄을 나누고 앞 줄의 들여쓰기를 잇는다. 앞 줄에 닫히지 않은 '{'가 있으면 한 단계 더 들이고, 짝이
// 되는 '}'가 caret 뒤에 있으면 그다음 줄로 내린다.
Result<void> PlanNewLine(const CodeDocument& document, const CodeHighlighter& highlighter,
                         const CodeSelection& selection, const CodeIndentStyle& style,
                         CodeEditPlan& plan) noexcept;

} // namespace rocks::ui
