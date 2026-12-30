#include "../Private/Common/UiLanguageTags.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Platform/UiLanguages.h>
#include <TestSupport/Test.h>
#include <string.h>

using namespace rocks;
namespace ui_languages_tests_file {

using namespace rocks::platform;

// OS UI 언어 목록 시험이다(Platform/UiLanguages.h — Docs/Design/Localization 8.2절, LZ3d2).

// out의 index번째 태그가 expected인지다.
bool TagIs(const PreferredUiLanguages& out, usize index, const char* expected) noexcept {
    const usize bytes = strlen(expected);
    return index < out.count && out.bytes[index] == bytes &&
           memcmp(out.tags[index], expected, bytes) == 0 && out.tags[index][bytes] == 0;
}

// raw 하나를 다듬은 결과다(빈 문자열이면 뺐다).
bool TrimsTo(const char* raw, const char* expected) noexcept {
    PreferredUiLanguages out;
    platform::detail::AppendUiLanguageTag(out, raw, strlen(raw));
    if (expected[0] == 0) {
        return out.count == 0 && out.skipped == 1;
    }

    return out.count == 1 && out.skipped == 0 && TagIs(out, 0, expected);
}

TEST(UiLanguages_TrimsExtensions) {
    CHECK(TrimsTo("ko-KR", "ko-KR"));
    CHECK(TrimsTo("zh-Hant-TW", "zh-Hant-TW"));
    // POSIX 꼴: 문자 집합과 modifier를 뗀다(정규화는 CultureTag::Parse 몫).
    CHECK(TrimsTo("ko_KR.UTF-8", "ko_KR"));
    CHECK(TrimsTo("de_DE@euro", "de_DE"));
    CHECK(TrimsTo("sr_RS.UTF-8@latin", "sr_RS"));
    // 첫 한 글자 subtag 앞까지다.
    CHECK(TrimsTo("en-US-u-mu-celsius", "en-US"));
    CHECK(TrimsTo("ja-JP-x-private", "ja-JP"));
    CHECK(TrimsTo("de-t-en", "de"));
    // 첫 subtag(언어)는 한 글자여도 자르지 않는다(Parse가 거부한다).
    CHECK(TrimsTo("x-private", "x-private"));
    // 비면 뺀다.
    CHECK(TrimsTo("", ""));
    CHECK(TrimsTo(".UTF-8", ""));
}

TEST(UiLanguages_TrimsWindowsSortSuffix) {
    for (const char* name : {"de-DE_phoneb", "de-DE"}) {
        const usize length = platform::detail::TrimWindowsSortSuffix(name, strlen(name));
        CHECK(length == strlen("de-DE"));
    }

    CHECK(platform::detail::TrimWindowsSortSuffix("", 0) == 0);
    CHECK(platform::detail::TrimWindowsSortSuffix("_x", 2) == 0);
}

TEST(UiLanguages_SkipsLongAndExtraTags) {
    char longTag[MaxUiLanguageTagBytes + 2] = {};
    memset(longTag, 'a', MaxUiLanguageTagBytes + 1);
    PreferredUiLanguages out;
    platform::detail::AppendUiLanguageTag(out, longTag, MaxUiLanguageTagBytes + 1);
    CHECK(out.count == 0);
    CHECK(out.skipped == 1);
    // 한도 그대로는 넣는다.
    platform::detail::AppendUiLanguageTag(out, longTag, MaxUiLanguageTagBytes);
    CHECK(out.count == 1);
    CHECK(out.bytes[0] == MaxUiLanguageTagBytes);

    PreferredUiLanguages full;
    for (usize index = 0; index < MaxPreferredUiLanguages + 3; ++index) {
        platform::detail::AppendUiLanguageTag(full, "en", 2);
    }

    CHECK(full.count == MaxPreferredUiLanguages);
    CHECK(full.skipped == 3);
}

TEST(UiLanguages_SplitsList) {
    const char list[] = "ko-KR,en-US-u-fw-mon,,ja";
    PreferredUiLanguages out;
    platform::detail::AppendUiLanguageList(out, list, sizeof(list) - 1, ',');
    REQUIRE(out.count == 3);
    CHECK(TagIs(out, 0, "ko-KR"));
    CHECK(TagIs(out, 1, "en-US"));
    CHECK(TagIs(out, 2, "ja"));
    CHECK(out.skipped == 1);

    PreferredUiLanguages empty;
    platform::detail::AppendUiLanguageList(empty, list, 0, ',');
    CHECK(empty.count == 0);
    CHECK(empty.skipped == 0);
}

// 이 플랫폼의 실제 호출이다. Windows·Apple은 OS에서 바로 읽어 성공하고 등록은 Unsupported다.
// Android는 시험 실행기가 Launch를 거치지 않으면 등록 전이라 NotFound다.
TEST(UiLanguages_PlatformCall) {
    PreferredUiLanguages out;
    const FileStatus read = GetPreferredUiLanguages(out);
    if (!IsAndroid) {
        REQUIRE(read);
        // 사용자 계정에는 UI 언어가 적어도 하나 있다.
        CHECK(out.count >= 1);
        for (usize index = 0; index < out.count; ++index) {
            CHECK(out.bytes[index] != 0);
            CHECK(out.tags[index][out.bytes[index]] == 0);
        }

        CHECK(RegisterPreferredUiLanguages("ko-KR").code == FileCode::Unsupported);
        return;
    }

    if (!read) {
        CHECK(read.code == FileCode::NotFound);
        CHECK(out.count == 0);
    }

    CHECK(RegisterPreferredUiLanguages(nullptr).code == FileCode::InvalidArgument);
    static char tooLong[MaxUiLanguageListBytes + 2] = {};
    memset(tooLong, 'a', MaxUiLanguageListBytes + 1);
    CHECK(RegisterPreferredUiLanguages(tooLong).code == FileCode::InvalidArgument);

    // 등록한 목록을 쉼표로 나누고 확장을 뗀다. 빈 값은 빈 목록이다.
    REQUIRE(RegisterPreferredUiLanguages("ko-KR,en-US-u-mu-celsius"));
    REQUIRE(GetPreferredUiLanguages(out));
    REQUIRE(out.count == 2);
    CHECK(TagIs(out, 0, "ko-KR"));
    CHECK(TagIs(out, 1, "en-US"));
    REQUIRE(RegisterPreferredUiLanguages(""));
    REQUIRE(GetPreferredUiLanguages(out));
    CHECK(out.count == 0);
}

// 지역 서식 언어도 같은 규칙이다. 항목은 많아야 하나다.
TEST(UiLanguages_FormatLanguagePlatformCall) {
    PreferredUiLanguages out;
    const FileStatus read = GetPreferredFormatLanguage(out);
    if (!IsAndroid) {
        REQUIRE(read);
        REQUIRE(out.count == 1);
        CHECK(out.bytes[0] != 0);
        CHECK(memchr(out.tags[0], '@', out.bytes[0]) == nullptr);
        CHECK(RegisterPreferredFormatLanguage("de-DE").code == FileCode::Unsupported);
        return;
    }

    if (!read) {
        CHECK(read.code == FileCode::NotFound);
        CHECK(out.count == 0);
    }

    CHECK(RegisterPreferredFormatLanguage(nullptr).code == FileCode::InvalidArgument);
    // UI 언어 목록과 따로다.
    REQUIRE(RegisterPreferredUiLanguages("ko-KR"));
    REQUIRE(RegisterPreferredFormatLanguage("de-DE-u-nu-latn"));
    REQUIRE(GetPreferredFormatLanguage(out));
    REQUIRE(out.count == 1);
    CHECK(TagIs(out, 0, "de-DE"));
    REQUIRE(GetPreferredUiLanguages(out));
    CHECK(TagIs(out, 0, "ko-KR"));
}

} // namespace ui_languages_tests_file
