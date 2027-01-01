#pragma once

#include <ToolElements/Code/CodeTokenKind.h>
#include <UiCore/Styles/CodeEditorStyle.h>

namespace rocks::ui {

// 구문 조각의 글자색이다. 돌려준 것은 colors 안의 값이다.
const ColorRef& SyntaxColorOf(const CodeSyntaxColors& colors, CodeTokenKind kind) noexcept;

} // namespace rocks::ui
