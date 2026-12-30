#pragma once

#include <Core/Text/StringView.h>

// 필터 글자 나누기 공용 판정이다(필터 식·검색 콤보 — Docs/Design/UiToolkit 41.1절).
namespace rocks::ui::detail {

// at의 공백 byte 길이다(아니면 0). ASCII 공백과 NBSP·U+1680·U+2000–U+200A·U+202F·U+205F·U+3000
// (UE FChar::IsWhitespace — 한중일 입력기의 전각 공백도 나눔).
inline usize FilterSpaceLength(StringView text, usize at) noexcept {
    const auto* bytes = reinterpret_cast<const unsigned char*>(text.Data());
    const usize count = text.ByteCount();
    const unsigned char c = bytes[at];
    if (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f') {
        return 1;
    }

    if (c == 0xC2 && at + 1 < count && bytes[at + 1] == 0xA0) {
        return 2;
    }

    if (at + 2 >= count) {
        return 0;
    }

    const unsigned char second = bytes[at + 1];
    const unsigned char third = bytes[at + 2];
    const bool space =
        (c == 0xE1 && second == 0x9A && third == 0x80) ||
        (c == 0xE2 && second == 0x80 && ((third >= 0x80 && third <= 0x8A) || third == 0xAF)) ||
        (c == 0xE2 && second == 0x81 && third == 0x9F) ||
        (c == 0xE3 && second == 0x80 && third == 0x80);
    return space ? 3 : 0;
}

} // namespace rocks::ui::detail
