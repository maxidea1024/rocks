#pragma once

#include <Localization/Text.h>
#include <ToolElements/Code/CodeDiagnosticSeverity.h>
#include <ToolElements/Code/CodeRange.h>

namespace rocks::ui {

// 코드에 다는 컴파일 결과 하나다(Docs/Design/UiToolkit 53.13.7절 — CodeView::SetDiagnostics).
//
// 사용 예:
//   const CodeDiagnostic found[] = {
//       {.range = {{4, 8}, {4, 12}}, .message = Text::FromValue("undeclared identifier 'rock'")}};
//   (void)view->SetDiagnostics(found);
struct CodeDiagnostic {
    // 비어 있으면 그 줄의 글자 전체다(줄만 아는 컴파일러).
    CodeRange range{};
    CodeDiagnosticSeverity severity = CodeDiagnosticSeverity::Error;
    Text message{};
};

} // namespace rocks::ui
