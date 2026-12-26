#include <Platform/UiLanguages.h>

#include "../Common/UiLanguageTags.h"

#include <Platform/Win64/WindowsHeadersBegin.h>

#include <Windows.h>

#include <Platform/Win64/WindowsHeadersEnd.h>

namespace rocks::platform {

namespace {

// GetUserPreferredUILanguages가 채우는 목록(이중 NUL 종료 UTF-16)의 최대 글자 수다. 넘으면
// Overflow다(언어 수십 개를 넘는 목록은 없다).
constexpr ULONG UiLanguageListChars = 4096;

// ASCII의 마지막 글자다. 언어 이름에 이보다 큰 글자가 있으면 태그가 아니다.
constexpr wchar_t UiLanguageAsciiLast = 0x7F;

// 이름 하나를 옮길 칸이다(확장을 떼기 전 — 떼고 나서 MaxUiLanguageTagBytes를 넘으면
// AppendUiLanguageTag가 뺀다).
constexpr usize UiLanguageRawBytes = MaxUiLanguageTagBytes * 2;

} // namespace

FileStatus GetPreferredUiLanguages(PreferredUiLanguages& out) noexcept {
    out = {};
    ULONG languages = 0;
    ULONG chars = 0;
    if (!GetUserPreferredUILanguages(MUI_LANGUAGE_NAME, &languages, nullptr, &chars)) {
        return {FileCode::SystemError, static_cast<uint32>(GetLastError())};
    }

    if (chars > UiLanguageListChars) {
        return {FileCode::Overflow, 0};
    }

    wchar_t list[UiLanguageListChars] = {};
    chars = UiLanguageListChars;
    if (!GetUserPreferredUILanguages(MUI_LANGUAGE_NAME, &languages, list, &chars)) {
        // 두 호출 사이에 목록이 커졌으면 칸이 모자란 것이다.
        const DWORD error = GetLastError();
        return {error == ERROR_INSUFFICIENT_BUFFER ? FileCode::Overflow : FileCode::SystemError,
                static_cast<uint32>(error)};
    }

    // 항목은 NUL로 나뉘고 빈 항목(이중 NUL)에서 끝난다. 언어 이름은 ASCII다 — ASCII가 아닌 글자가
    // 든 항목은 태그가 아니므로 뺀다.
    usize index = 0;
    while (index < chars && list[index] != 0) {
        char tag[UiLanguageRawBytes] = {};
        usize length = 0;
        bool ascii = true;
        for (; index < chars && list[index] != 0; ++index) {
            if (list[index] > UiLanguageAsciiLast) {
                ascii = false;
            } else if (length < sizeof(tag)) {
                tag[length] = static_cast<char>(list[index]);
                ++length;
            } else {
                ascii = false;
            }
        }

        ++index;
        if (!ascii) {
            ++out.skipped;
            continue;
        }

        detail::AppendUiLanguageTag(out, tag, length);
    }

    return {};
}

FileStatus RegisterPreferredUiLanguages(const char*) noexcept {
    return {FileCode::Unsupported, 0};
}

FileStatus GetPreferredFormatLanguage(PreferredUiLanguages& out) noexcept {
    out = {};
    wchar_t name[LOCALE_NAME_MAX_LENGTH] = {};
    // 돌려주는 글자 수는 끝 NUL을 포함한다.
    const int chars = GetUserDefaultLocaleName(name, LOCALE_NAME_MAX_LENGTH);
    if (chars <= 0) {
        return {FileCode::SystemError, static_cast<uint32>(GetLastError())};
    }

    char tag[LOCALE_NAME_MAX_LENGTH] = {};
    usize length = 0;
    for (; name[length] != 0; ++length) {
        if (name[length] > UiLanguageAsciiLast) {
            ++out.skipped;
            return {};
        }

        tag[length] = static_cast<char>(name[length]);
    }

    detail::AppendUiLanguageTag(out, tag, detail::TrimWindowsSortSuffix(tag, length));
    return {};
}

FileStatus RegisterPreferredFormatLanguage(const char*) noexcept {
    return {FileCode::Unsupported, 0};
}

} // namespace rocks::platform
