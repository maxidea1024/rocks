#include <Platform/UiLanguages.h>

#include "../Common/UiLanguageTags.h"

#include <CoreFoundation/CoreFoundation.h>

namespace rocks::platform {

namespace {

// CFString 하나를 UTF-8로 옮길 칸이다(확장을 떼기 전 태그 — 떼고 나서 MaxUiLanguageTagBytes를
// 넘으면 AppendUiLanguageTag가 뺀다).
constexpr usize AppleUiLanguageRawBytes = MaxUiLanguageTagBytes * 4;

} // namespace

// macOS·iOS: 사용자 선호 언어(시스템 설정의 언어 순서)다. 앱별 언어 설정이 있으면 그 값이 앞에
// 온다.
FileStatus GetPreferredUiLanguages(PreferredUiLanguages& out) noexcept {
    out = {};
    CFArrayRef languages = CFLocaleCopyPreferredLanguages();
    if (languages == nullptr) {
        return {FileCode::SystemError, 0};
    }

    const CFIndex count = CFArrayGetCount(languages);
    for (CFIndex index = 0; index < count; ++index) {
        const void* item = CFArrayGetValueAtIndex(languages, index);
        char raw[AppleUiLanguageRawBytes] = {};
        if (item == nullptr || CFGetTypeID(item) != CFStringGetTypeID() ||
            !CFStringGetCString(static_cast<CFStringRef>(item), raw, sizeof(raw),
                                kCFStringEncodingUTF8)) {
            ++out.skipped;
            continue;
        }

        usize length = 0;
        while (length < sizeof(raw) && raw[length] != 0) {
            ++length;
        }

        detail::AppendUiLanguageTag(out, raw, length);
    }

    CFRelease(languages);
    return {};
}

FileStatus RegisterPreferredUiLanguages(const char*) noexcept {
    return {FileCode::Unsupported, 0};
}

} // namespace rocks::platform
