#include "TextCatalogTestSupport.h"

#include <Localization/CultureTag.h>
#include <TextCatalog/CultureNames.h>

using namespace rocks;
namespace culture_names_tests_file {

// 언어 표시 이름 시험이다(Docs/Design/Localization 8.4절 "LZ5e5b 구현 규칙" — 기대값은 vendored
// CLDR 49 localenames의 값이다).

// 시험 태그다(읽지 못하면 실패를 남기고 빈 태그 — 이름 함수가 InvalidArgument로 거부한다).
CultureTag Tag(StringView text) noexcept {
    auto parsed = CultureTag::Parse(text);
    CHECK(parsed);
    return parsed ? parsed.Value() : CultureTag();
}

// culture를 display 언어로 쓴 이름이 expected인지 본다.
void ExpectName(StringView culture, StringView display, StringView expected) noexcept {
    auto name = CultureDisplayName(Tag(culture), Tag(display));
    REQUIRE(name);
    CHECK(name.Value().View() == expected);
}

// 언어 이름만, 다른 언어로, 자기 언어로.
TEST(CultureNames_LanguageNames) {
    ExpectName("ko", "en", "Korean");
    ExpectName("en", "ko", "영어");
    ExpectName("ko", "ko", "한국어");
    ExpectName("und", "en", "Unknown language");
}

// 문자 체계·지역·변형은 localeSeparator로 잇고 localePattern으로 붙인다(ICU 표준 이름 — 방언
// 이름을 쓰지 않는다).
TEST(CultureNames_Qualifiers) {
    ExpectName("en-GB", "en", "English (United Kingdom)");
    ExpectName("zh-Hans", "en", "Chinese (Simplified)");
    ExpectName("sr-Latn-RS", "en", "Serbian (Latin, Serbia)");
    ExpectName("ca-ES-valencia", "en", "Catalan (Spain, Valencian)");
    ExpectName("nb-NO", "en", "Norwegian Bokmål (Norway)");
    // 패턴과 구분자도 표시 로캘의 것이다(중국어는 전각 괄호, 일본어는 "、" — 구분자의 {0}·{1}
    // 사이만).
    ExpectName("zh-Hans", "zh-Hans", "中文（简体）");
    ExpectName("sr-Latn-RS", "ja", "セルビア語 (ラテン文字、セルビア)");
}

// 뒤 이름들 속 괄호는 대괄호다(ICU): 패턴에 전각 괄호가 있으면 전각 괄호를, 없으면 ASCII 괄호를
// 바꾼다. 언어 이름은 바꾸지 않는다.
TEST(CultureNames_ParensInQualifiers) {
    ExpectName("en-MM", "en", "English (Myanmar [Burma])");
    ExpectName("zh-HK", "ko", "중국어(홍콩[중국 특별행정구])");
    ExpectName("fr-CD", "zh-Hans", "法语（刚果［金］）");
}

// 변형은 하나씩 이름을 찾아 구분자로 잇는다(ICU는 여러 변형을 한 키로 찾아 코드를 쓴다 — 8.4절).
TEST(CultureNames_SeveralVariants) {
    ExpectName("ca-ES-polyton-valencia", "en", "Catalan (Spain, Polytonic, Valencian)");
}

// 표시 로캘은 부모 사슬에서 고른다: pt-PT는 pt의 테이블, zh-TW는 zh-Hant의 테이블이다. 변형이
// 있는 표시 언어는 변형 로캘(el-polyton)을 먼저 본다.
TEST(CultureNames_DisplayLocaleChain) {
    ExpectName("ko", "pt-PT", "coreano");
    ExpectName("en", "pt-PT", "inglês");
    ExpectName("ko", "zh-TW", "韓文");
    ExpectName("el", "el-polyton", "Ἑλληνικά");
    ExpectName("el-polyton", "el-polyton", "Ἑλληνικά (Πολυτονικό)");
}

// 테이블에 없는 표시 언어는 root(코드)이고, 코드 집합 밖 subtag는 코드 그대로다(UTS #35). 지역은
// 모든 코드에 이름이 있다(UE처럼 남극도).
TEST(CultureNames_CodesWhenNamesAreMissing) {
    // likely subtags에는 있지만 이름 테이블에 없는 언어(라틴어)와 likely subtags에도 없는
    // 언어(qaa).
    ExpectName("ko", "la", "ko");
    ExpectName("en-GB", "la", "en (GB)");
    ExpectName("ko", "qaa", "ko");
    // 코드 집합 밖 언어(availableLocales에 없는 라틴어)·문자 체계(Zsye).
    ExpectName("la", "en", "la");
    ExpectName("en-Zsye", "en", "English (Zsye)");
    ExpectName("ko-Kore", "en", "Korean (Korean)");
    ExpectName("en-AQ", "en", "English (Antarctica)");
}

// 자기 이름은 자기 언어의 테이블이다.
TEST(CultureNames_NativeNames) {
    auto japanese = CultureNativeName(Tag("ja"));
    REQUIRE(japanese);
    CHECK(japanese.Value().View() == "日本語");
    auto canadian = CultureNativeName(Tag("fr-CA"));
    REQUIRE(canadian);
    CHECK(canadian.Value().View() == "français (Canada)");
    auto bokmal = CultureNativeName(Tag("nb"));
    REQUIRE(bokmal);
    CHECK(bokmal.Value().View() == "norsk bokmål");
}

// 언어를 고르는 목록의 글자는 화면 언어 이름과 자기 이름이고, 둘이 같으면 하나다.
TEST(CultureNames_OptionNames) {
    auto korean = CultureOptionName(Tag("ko"), Tag("en"));
    REQUIRE(korean);
    CHECK(korean.Value().View() == "Korean [한국어]");
    auto english = CultureOptionName(Tag("en"), Tag("en"));
    REQUIRE(english);
    CHECK(english.Value().View() == "English");
    auto pseudo = CultureOptionName(Tag("ko"), Tag("en-XA"));
    REQUIRE(pseudo);
    CHECK(pseudo.Value().View() == "Korean [한국어]");
    CHECK(CultureOptionName(Tag("en-XA"), Tag("en")).Error() == ErrorCode::InvalidArgument);
    CHECK(CultureOptionName(CultureTag(), Tag("en")).Error() == ErrorCode::InvalidArgument);
}

// 빈 태그와 pseudo 언어는 InvalidArgument다.
TEST(CultureNames_RejectsNonLanguages) {
    CHECK(CultureDisplayName(CultureTag(), Tag("en")).Error() == ErrorCode::InvalidArgument);
    CHECK(CultureDisplayName(Tag("en"), CultureTag()).Error() == ErrorCode::InvalidArgument);
    CHECK(CultureDisplayName(Tag("pseudo"), Tag("en")).Error() == ErrorCode::InvalidArgument);
    CHECK(CultureDisplayName(Tag("en"), Tag("en-XA")).Error() == ErrorCode::InvalidArgument);
    CHECK(CultureNativeName(Tag("pseudo")).Error() == ErrorCode::InvalidArgument);
}

} // namespace culture_names_tests_file
