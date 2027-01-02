#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>

namespace rocks::ui {

// Output Log의 검색과 분류 차례가 함께 쓰는 ASCII 대소문자 접기다.
inline char FoldAscii(char c) noexcept {
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
}

// text에서 word가 처음 나오는 byte 자리다(ASCII 대소문자 무시). 없으면 StringView::NotFound, word가
// 비면 0이다.
inline usize FindFolded(StringView text, StringView word) noexcept {
    const usize length = text.ByteCount();
    const usize wordLength = word.ByteCount();
    for (usize i = 0; i + wordLength <= length; ++i) {
        usize j = 0;
        while (j < wordLength && FoldAscii(text.Data()[i + j]) == FoldAscii(word.Data()[j])) {
            ++j;
        }

        if (j == wordLength) {
            return i;
        }
    }

    return StringView::NotFound;
}

} // namespace rocks::ui
