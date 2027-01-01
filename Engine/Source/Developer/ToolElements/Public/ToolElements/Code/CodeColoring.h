#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <UiCore/Styles/CodeEditorStyle.h>
#include <UiFramework/Text/RichText/RichTextColorRange.h>

namespace rocks::ui {

class CodeTokenizer;

// ColorizeCode가 칠하는 앞부분의 크기다. 나머지는 색을 입히지 않는다.
inline constexpr usize CodeColoringByteLimit = 64 * 1024;

// 여러 줄 글의 구문 색을 구간으로 out에 더한다(Docs/Design/UiToolkit 53.13.3a절). 편집기가 아닌
// 곳에서 코드를 보일 때 쓴다: RichText::SetColorRanges에 그대로 준다. 이름처럼 색이 따로 없는
// 글자는 구간을 만들지 않으므로 글의 색으로 보인다. 오류: 할당 실패(out은 어디까지 찼는지 정하지
// 않는다).
//
// 사용 예:
//   Array<RichTextColorRange> colors(allocator);
//   if (ColorizeCode(*tokenizer, code, DefaultCodeEditorStyle().syntax, colors)) {
//       (void)text->SetColorRanges(colors.View());
//   }
ROCKS_TOOLELEMENTS_API Result<void> ColorizeCode(const CodeTokenizer& tokenizer, StringView code,
                                                 const CodeSyntaxColors& colors,
                                                 Array<RichTextColorRange>& out) noexcept;

} // namespace rocks::ui
