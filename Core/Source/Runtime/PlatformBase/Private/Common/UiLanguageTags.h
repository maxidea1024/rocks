#pragma once

#include <Platform/UiLanguages.h>

// OS UI 언어 태그 다듬기다(Docs/Design/Localization 8.2절 "OS 언어 목록" — Win64·Apple·Android가
// 같이 쓴다). 확장을 떼고 PreferredUiLanguages에 넣는다.
namespace rocks::platform::detail {

// raw(bytes)에서 확장을 뗀 길이다: `.`·`@` 앞까지, 그다음 첫 한 글자 subtag(`-u-`·`-t-`·`-x-`)의
// 앞 구분자까지. 첫 subtag(언어)는 한 글자여도 자르지 않는다(`i-klingon`은 Parse가 별칭으로 읽고
// `x-…`는 거부한다).
inline usize TrimUiLanguageTag(const char* raw, usize bytes) noexcept {
    usize length = 0;
    while (length < bytes && raw[length] != '.' && raw[length] != '@') {
        ++length;
    }

    usize subtagStart = 0;
    for (usize index = 0; index <= length; ++index) {
        const bool end = index == length || raw[index] == '-' || raw[index] == '_';
        if (!end) {
            continue;
        }

        if (subtagStart != 0 && index - subtagStart == 1) {
            return subtagStart - 1;
        }

        subtagStart = index + 1;
    }

    return length;
}

// raw(bytes)를 다듬어 out에 넣는다. 다듬은 결과가 비었거나 MaxUiLanguageTagBytes를 넘거나 out이
// 가득 찼으면 skipped를 센다.
inline void AppendUiLanguageTag(PreferredUiLanguages& out, const char* raw, usize bytes) noexcept {
    const usize length = TrimUiLanguageTag(raw, bytes);
    if (length == 0 || length > MaxUiLanguageTagBytes || out.count == MaxPreferredUiLanguages) {
        ++out.skipped;
        return;
    }

    for (usize index = 0; index < length; ++index) {
        out.tags[out.count][index] = raw[index];
    }

    out.tags[out.count][length] = 0;
    out.bytes[out.count] = length;
    ++out.count;
}

// Windows locale 이름(raw, bytes)에서 정렬 꼬리(`de-DE_phoneb`의 `_` 뒤)를 뗀 길이다. Windows
// 이름은 subtag를 `-`로만 나누므로 `_`는 정렬 꼬리뿐이다.
inline usize TrimWindowsSortSuffix(const char* raw, usize bytes) noexcept {
    usize length = 0;
    while (length < bytes && raw[length] != '_') {
        ++length;
    }

    return length;
}

// separator로 이은 목록(list, bytes)을 항목마다 AppendUiLanguageTag로 넣는다. 빈 항목(`a,,b`)도
// skipped로 센다.
inline void AppendUiLanguageList(PreferredUiLanguages& out, const char* list, usize bytes,
                                 char separator) noexcept {
    if (bytes == 0) {
        return;
    }

    usize start = 0;
    for (usize index = 0; index <= bytes; ++index) {
        if (index == bytes || list[index] == separator) {
            AppendUiLanguageTag(out, list + start, index - start);
            start = index + 1;
        }
    }
}

} // namespace rocks::platform::detail
