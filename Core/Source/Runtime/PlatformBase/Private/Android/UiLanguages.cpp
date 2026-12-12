#include <Platform/UiLanguages.h>

#include "../Common/UiLanguageTags.h"

#include <Platform/Sync.h>

namespace rocks::platform {

namespace {

// Launch가 등록한 목록이다(LocaleList.toLanguageTags() — 쉼표로 이은 BCP 47 태그).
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

} // namespace

// Android: 앱의 언어 목록은 Java LocaleList에만 있어 Launch가 시작할 때 JNI로 읽어 등록한다
// (Launch/Private/Android/AndroidActivity.cpp). 앱별 언어(Android 13)가 있으면 그 값이 앞에 온다.
FileStatus GetPreferredUiLanguages(PreferredUiLanguages& out) noexcept {
    out = {};
    AndroidUiLanguageList& languages = RegisteredAndroidUiLanguages();
    LockGuard lock(languages.gate);
    if (!languages.registered) {
        return {FileCode::NotFound, 0};
    }

    detail::AppendUiLanguageList(out, languages.list, languages.bytes, ',');
    return {};
}

FileStatus RegisterPreferredUiLanguages(const char* tags) noexcept {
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

    AndroidUiLanguageList& languages = RegisteredAndroidUiLanguages();
    LockGuard lock(languages.gate);
    for (usize index = 0; index < bytes; ++index) {
        languages.list[index] = tags[index];
    }

    languages.bytes = bytes;
    languages.registered = true;
    return {};
}

} // namespace rocks::platform
