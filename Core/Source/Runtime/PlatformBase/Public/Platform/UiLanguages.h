#pragma once

#include <Platform/File.h>

// OS가 사용자에게 보이는 UI 언어 목록이다(Docs/Design/Localization 8.2절 "OS 언어 목록", LZ3d2).
// 엔진은 이 목록을 처음 언어 고르기의 셋째 순서로 쓴다(TextCatalog ReadOsUiLanguages).
//
// - Windows: GetUserPreferredUILanguages(MUI_LANGUAGE_NAME).
// - macOS·iOS: CFLocaleCopyPreferredLanguages.
// - Android: Launch가 시작할 때 JNI로 LocaleList.getDefault().toLanguageTags()를 읽어
//   RegisterPreferredUiLanguages로 등록한 값이다(등록 전 NotFound).
//
// 태그는 OS 표기 그대로(`ko-KR`, `zh-Hant-TW`, `en_US`)이고 확장만 뗀다: `.`·`@` 뒤(POSIX 꼴
// `ko_KR.UTF-8@euro`), 첫 한 글자 subtag(`-u-`·`-t-`·`-x-`) 앞까지. 정규화는 Localization
// CultureTag::Parse가 한다. 이 층은 로그를 남기지 못하므로 뺀 항목 수를 skipped로 돌려준다.
namespace rocks::platform {

// 돌려주는 언어의 최대 수다. 넘는 뒤 항목은 skipped로 센다.
inline constexpr usize MaxPreferredUiLanguages = 16;

// 확장을 뗀 태그 하나의 최대 byte 수다(Localization MaxCultureTagBytes와 같다). 넘으면 그 항목을
// 빼고 skipped로 센다.
inline constexpr usize MaxUiLanguageTagBytes = 64;

// RegisterPreferredUiLanguages가 받는 목록 전체의 최대 byte 수다.
inline constexpr usize MaxUiLanguageListBytes = 4096;

// OS 선호 순의 UI 언어 태그다. 고정 크기라 할당하지 않는다.
struct PreferredUiLanguages {
    // 태그 바이트다(NUL로 끝난다). 앞 count개만 쓴다.
    char tags[MaxPreferredUiLanguages][MaxUiLanguageTagBytes + 1] = {};
    usize bytes[MaxPreferredUiLanguages] = {};
    usize count = 0;
    // 확장을 떼니 비었거나, 너무 길거나, MaxPreferredUiLanguages를 넘어 뺀 항목 수다.
    usize skipped = 0;
};

// OS의 UI 언어 목록을 out에 채운다(out을 먼저 비운다). 빈 목록은 성공이다. 실패하면 out은 빈
// 목록이다. 어느 스레드에서 불러도 된다.
//
// 실패: Android에서 등록 전 NotFound, OS 호출 실패 SystemError(nativeError — Windows GetLastError),
// Windows 목록이 4096 UTF-16 글자를 넘음(두 호출 사이에 커진 경우 포함) Overflow.
//
// 사용 예:
//   PreferredUiLanguages languages;
//   if (GetPreferredUiLanguages(languages)) {
//       for (usize index = 0; index < languages.count; ++index) { Use(languages.tags[index]); }
//   }
ROCKS_PLATFORMBASE_API FileStatus GetPreferredUiLanguages(PreferredUiLanguages& out) noexcept;

// OS가 앱에 준 UI 언어 목록(BCP 47 태그를 쉼표로 이은 UTF-8, NUL 종료 — Android
// LocaleList.toLanguageTags())을 등록한다. Android Launch가 시작할 때 부른다. 여러 번 부르면
// 마지막 값이 쓰이며 스레드 안전하다. 빈 값은 빈 목록으로 등록한다(GetPreferredUiLanguages가 0개로
// 성공). 실패: null·MaxUiLanguageListBytes를 넘는 값은 InvalidArgument. OS에서 바로 읽는
// 플랫폼(Windows·macOS·iOS)은 Unsupported다.
//
// 사용 예(Android Launch — JNI로 읽은 값):
//   (void)RegisterPreferredUiLanguages("ko-KR,en-US");
ROCKS_PLATFORMBASE_API FileStatus RegisterPreferredUiLanguages(const char* tags) noexcept;

} // namespace rocks::platform
