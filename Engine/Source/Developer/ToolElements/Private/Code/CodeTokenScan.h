#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <ToolElements/Code/CodeToken.h>

namespace rocks::ui {

// 줄 단위 토큰기들이 함께 쓰는 훑기다(Docs/Design/UiToolkit 53.13.3·53.13.3a절). 자리는 모두 줄
// 안의 byte다.

// 따옴표 글의 끝이다. 닫히지 않았으면 end는 줄 끝이고, continues는 줄 끝의 \로 다음 줄에
// 이어지는지다.
struct QuotedEnd {
    usize end = 0;
    bool closed = false;
    bool continues = false;
};

bool IsCodeDigit(char value) noexcept;
bool IsCodeSpace(char value) noexcept;
// at 자리에 first와 second가 이어 있는지다.
bool IsCodePair(StringView line, usize at, char first, char second) noexcept;
// at부터 공백이 아닌 첫 자리다. 없으면 줄 끝이다.
usize SkipCodeSpaces(StringView line, usize at) noexcept;
// 블록 주석이 끝난 다음 자리다. 끝나지 않으면 줄 끝이고 closed가 거짓이다.
usize FindBlockCommentEnd(StringView line, usize at, bool& closed) noexcept;
// at은 여는 따옴표다.
QuotedEnd FindQuotedEnd(StringView line, usize at) noexcept;
// 앞 줄에서 열린 quote 글이 at부터 이어질 때의 끝이다. escapes가 거짓이면 \를 글자로 읽는다(YAML의
// 작은따옴표).
QuotedEnd FindQuotedEndFrom(StringView line, usize at, char quote, bool escapes = true) noexcept;
// at에서 시작하는 숫자의 끝이다(부호는 넘긴 뒤에 부른다). 1e-3의 부호와 16진수를 안다.
// separators면 자릿수를 나누는 작은따옴표(C++의 1'000)도 숫자다.
usize FindNumberEnd(StringView line, usize at, bool separators = false) noexcept;
// 조각을 더한다. 이 줄의 앞 조각(first부터)과 종류가 같으면 그것을 늘린다.
Result<void> AddCodeToken(Array<CodeToken>& out, usize first, usize end,
                          CodeTokenKind kind) noexcept;

} // namespace rocks::ui
