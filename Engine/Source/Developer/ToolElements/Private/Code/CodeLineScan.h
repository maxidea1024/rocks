#pragma once

#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <ToolElements/Code/CodeRange.h>
#include <ToolElements/Code/CodeToken.h>

// 편집 규칙들이 함께 쓰는 한 줄 읽기다(Docs/Design/UiToolkit 53.13.5절).
namespace rocks::ui {

// 줄 앞 공백·탭의 byte 수와 칸 수다.
struct CodeLeading {
    usize bytes = 0;
    usize cells = 0;
};

CodeLeading MeasureLeading(StringView line, uint32 tabWidth) noexcept;

// 줄 앞 공백에서 cells칸을 넘지 않는 가장 먼 byte 자리다.
usize LeadingColumnAt(StringView line, usize cells, uint32 tabWidth) noexcept;

// 한꺼번에 들이거나 주석으로 바꿀 줄의 끝(이 줄은 빼고)이다. 여러 줄 선택이 다음 줄 맨 앞에서
// 끝나면 그 줄은 넣지 않는다.
usize SelectedLinesEnd(const CodeRange& range) noexcept;

// '('·'['·'{'의 짝이다. 여는 괄호가 아니면 0이다.
char ClosingBracket(char32_t open) noexcept;
bool IsClosingBracket(char32_t point) noexcept;

// line의 [begin, end) 안에서 문자열과 주석이 아닌 괄호마다 visit(자리, 글자)를 부른다. visit이
// 거짓이면 멈춘다. tokens는 그 줄을 나눈 조각이다.
template <typename Visit>
void VisitBrackets(StringView line, Span<const CodeToken> tokens, usize begin, usize end,
                   Visit&& visit) noexcept {
    usize token = 0;
    for (usize i = begin; i < end; ++i) {
        const char byte = line.Data()[i];
        if (ClosingBracket(byte) == 0 && !IsClosingBracket(byte)) {
            continue;
        }

        while (token < tokens.Size() && tokens[token].end <= i) {
            ++token;
        }

        const CodeTokenKind kind = token < tokens.Size() ? tokens[token].kind : CodeTokenKind::Text;
        if (kind != CodeTokenKind::String && kind != CodeTokenKind::Comment && !visit(i, byte)) {
            return;
        }
    }
}

} // namespace rocks::ui
