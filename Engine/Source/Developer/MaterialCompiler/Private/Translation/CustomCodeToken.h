#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>

// Custom HLSL 본문의 토큰 하나다(CustomCodeReader가 만든다).
namespace rocks::material::detail {

enum class CustomCodeTokenKind : uint8 {
    // 본문의 끝이다.
    End = 0,
    // 식별자나 예약어다.
    Word = 1,
    // 숫자로 시작하는 토큰이다(0x1F, 1e5, 0f). 소수점은 따로 읽힌다.
    Number = 2,
    // 문자열이나 문자 리터럴이다(따옴표 포함).
    String = 3,
    // 그 밖의 문자 하나다.
    Symbol = 4
};

struct CustomCodeToken {
    CustomCodeTokenKind kind = CustomCodeTokenKind::End;
    // 본문에서 이 토큰의 자리다.
    StringView text;

    bool IsWord(StringView word) const noexcept {
        return kind == CustomCodeTokenKind::Word && text == word;
    }

    bool IsSymbol(char symbol) const noexcept {
        return kind == CustomCodeTokenKind::Symbol && text.Data()[0] == symbol;
    }
};

} // namespace rocks::material::detail
