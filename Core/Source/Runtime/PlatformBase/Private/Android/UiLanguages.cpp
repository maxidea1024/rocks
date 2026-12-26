#include <Platform/UiLanguages.h>

#include "../Common/UiLanguageTags.h"

#include <Platform/Sync.h>

namespace rocks::platform {

namespace {

// Launch가 등록한 목록이다(쉼표로 이은 BCP 47 태그 — UI 언어 LocaleList.toLanguageTags(), 지역 서식
// 언어 Locale.toLanguageTag()).
struct AndroidUiLanguageList {
    Mutex gate;
    char list[MaxUiLanguageListBytes] = {};
    usize bytes = 0;
    bool registered = false;
};

AndroidUiLanguageList& RegisteredAndroidUiLanguages() noexcept {
    static AndroidUiLanguageList languages;
    return languages;
}

AndroidUiLanguageList& RegisteredAndroidFormatLanguage() noexcept {
    static AndroidUiLanguageList language;
    return language;
}

FileStatus ReadAndroidUiLanguages(AndroidUiLanguageList& from, PreferredUiLanguages& out) noexcept {
    out = {};
    LockGuard lock(from.gate);
    if (!from.registered) {
        return {FileCode::NotFound, 0};
    }

    detail::AppendUiLanguageList(out, from.list, from.bytes, ',');
    return {};
}

FileStatus StoreAndroidUiLanguages(AndroidUiLanguageList& to, const char* tags) noexcept {
    if (tags == nullptr) {
        return {FileCode::InvalidArgument, 0};
    }

    usize bytes = 0;
    while (bytes <= MaxUiLanguageListBytes && tags[bytes] != 0) {
        ++bytes;
    }

    if (bytes > MaxUiLanguageListBytes) {
        return {FileCode::InvalidArgument, 0};
    }

    LockGuard lock(to.gate);
    for (usize index = 0; index < bytes; ++index) {
        to.list[index] = tags[index];
    }

    to.bytes = bytes;
    to.registered = true;
    return {};
}

} // namespace

// Android: 앱의 언어 목록과 지역 서식 언어는 Java에만 있어 Launch가 시작할 때 JNI로 읽어 등록한다
// (Launch/Private/Android/AndroidActivity.cpp). 앱별 언어(Android 13)가 있으면 그 값이 앞에 온다.
FileStatus GetPreferredUiLanguages(PreferredUiLanguages& out) noexcept {
    return ReadAndroidUiLanguages(RegisteredAndroidUiLanguages(), out);
}

FileStatus RegisterPreferredUiLanguages(const char* tags) noexcept {
    return StoreAndroidUiLanguages(RegisteredAndroidUiLanguages(), tags);
}

FileStatus GetPreferredFormatLanguage(PreferredUiLanguages& out) noexcept {
    return ReadAndroidUiLanguages(RegisteredAndroidFormatLanguage(), out);
}

FileStatus RegisterPreferredFormatLanguage(const char* tag) noexcept {
    return StoreAndroidUiLanguages(RegisteredAndroidFormatLanguage(), tag);
}

} // namespace rocks::platform
