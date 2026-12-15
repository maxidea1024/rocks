#include "../Private/CldrRules.generated.h"
#include "CldrRuleExamples.generated.h"

#include <Base/NumericLimits.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NumberText.h>
#include <Localization/CultureRules.h>
#include <Localization/CultureTag.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>

// 언어 규칙 시험이다(Docs/Design/Localization 5.5절 "LZ4a 구현 규칙", 10장 CLDR 규칙 행): 생성 표의
// 키, 기수·서수 범주, 숫자 표기, 언어 찾기.
namespace rocks {

namespace {

Result<CultureRules> CultureRulesTestFind(StringView text) noexcept {
    auto tag = CultureTag::Parse(text);
    if (!tag) {
        return Result<CultureRules>::Failure(tag.Error());
    }

    return CultureRules::Find(tag.Value());
}

// text 언어의 기수 범주다(찾지 못하면 시험 실패와 Other).
PluralCategory CultureRulesTestCardinal(StringView text, const TextNumber& value) {
    auto rules = CultureRulesTestFind(text);
    CHECK(rules);
    return rules ? rules.Value().Cardinal(value) : PluralCategory::Other;
}

PluralCategory CultureRulesTestOrdinal(StringView text, const TextNumber& value) {
    auto rules = CultureRulesTestFind(text);
    CHECK(rules);
    return rules ? rules.Value().Ordinal(value) : PluralCategory::Other;
}

// text 언어로 value를 쓴 글자가 expected인지다.
bool CultureRulesTestShows(StringView text, const TextNumber& value, StringView expected,
                           bool grouping = true) {
    auto rules = CultureRulesTestFind(text);
    CHECK(rules);
    if (!rules) {
        return false;
    }

    SystemAllocator allocator;
    String out(allocator);
    rules.Value().FormatNumber(value, grouping, out);
    return out.View() == expected;
}

TextNumber CultureRulesTestReal(double value, uint8 minDigits, uint8 maxDigits) {
    TextNumber number = TextNumber::Real(value);
    number.minFractionDigits = minDigits;
    number.maxFractionDigits = maxDigits;
    return number;
}

// table의 키가 byte 순으로 엄격히 늘고, 키마다 런타임 정규화·비교형이 자기 자신인지다(그래야
// BuildCultureChain 단계가 그 키를 찾는다).
void CultureRulesTestCheckKeys(Span<const detail::cldr::LocaleIndex> table) {
    for (usize index = 0; index < table.Size(); ++index) {
        const StringView key(table[index].key);
        if (index > 0) {
            CHECK(StringView::CompareBytes(StringView(table[index - 1].key), key) < 0);
        }

        auto tag = CultureTag::Parse(key);
        REQUIRE(tag);
        auto form = CultureMatchForm(tag.Value());
        REQUIRE(form);
        CHECK(form.Value().View() == key);
    }
}

bool CultureRulesTestSameCategories(Span<const PluralCategory> actual,
                                    Span<const PluralCategory> expected) {
    if (actual.Size() != expected.Size()) {
        return false;
    }

    for (usize index = 0; index < actual.Size(); ++index) {
        if (actual[index] != expected[index]) {
            return false;
        }
    }

    return true;
}

} // namespace

TEST(CultureRules_GeneratedKeysAreSortedMatchForms) {
    CultureRulesTestCheckKeys(detail::cldr::NumberLocales);
    CultureRulesTestCheckKeys(detail::cldr::CardinalLocales);
    CultureRulesTestCheckKeys(detail::cldr::OrdinalLocales);
    CHECK(detail::cldr::NumberLocalesCount > 400);
    CHECK(detail::cldr::CardinalRuleSets[0].categoryCount == 1);
    CHECK(detail::cldr::OrdinalRuleSets[0].categoryCount == 1);
}

// 생성기가 시험 표에 낸 (CLDR id, 키)마다 런타임 비교형이 같은 키다(생성기와 런타임의 비교형
// 계산이 같다 — 5.5절 "표 키").
TEST(CultureRules_GeneratorKeysMatchTheRuntimeMatchForm) {
    CHECK(detail::cldr_test::IdKeysCount > 500);
    for (const detail::cldr_test::IdKey& entry : detail::cldr_test::IdKeys) {
        auto tag = CultureTag::Parse(StringView(entry.id));
        REQUIRE(tag);
        auto form = CultureMatchForm(tag.Value());
        REQUIRE(form);
        CHECK(form.Value().View() == StringView(entry.key));
    }
}

// CLDR 예시(@integer·@decimal)를 생성한 C++ 규칙과 피연산자 계산으로 고른다(생성기의 C# 평가기와
// 같은 결과 — 5.5절 "복수 규칙 문법"). 예시의 소수 자리는 보이는 자리다(min = max).
TEST(CultureRules_GeneratedRulesMatchCldrExamples) {
    CHECK(detail::cldr_test::RuleExamplesCount > 1000);
    for (const detail::cldr_test::RuleExample& example : detail::cldr_test::RuleExamples) {
        auto rules = CultureRulesTestFind(StringView(example.key));
        REQUIRE(rules);
        const StringView value(example.value);
        usize point = value.ByteCount();
        for (usize index = 0; index < value.ByteCount(); ++index) {
            if (value.Data()[index] == '.') {
                point = index;
            }
        }

        TextNumber number;
        if (point == value.ByteCount()) {
            auto parsed = TryParseUInt64(value);
            REQUIRE(parsed);
            number = TextNumber::Unsigned(parsed.Value());
        } else {
            auto parsed = TryParseDouble(value);
            REQUIRE(parsed);
            const uint8 digits = static_cast<uint8>(value.ByteCount() - point - 1);
            number = CultureRulesTestReal(parsed.Value(), digits, digits);
        }

        const PluralCategory chosen =
            example.ordinal ? rules.Value().Ordinal(number) : rules.Value().Cardinal(number);
        CHECK(chosen == example.category);
    }
}

TEST(CultureRules_CardinalCategoriesFollowCldr) {
    using N = TextNumber;
    constexpr PluralCategory OtherOnly[] = {PluralCategory::Other};
    constexpr StringView OtherOnlyLanguages[] = {"ko", "ja", "zh"};
    for (StringView language : OtherOnlyLanguages) {
        CHECK(CultureRulesTestCardinal(language, N::Signed(1)) == PluralCategory::Other);
        auto rules = CultureRulesTestFind(language);
        REQUIRE(rules);
        CHECK(CultureRulesTestSameCategories(rules.Value().CardinalCategories(), OtherOnly));
    }

    CHECK(CultureRulesTestCardinal("ru", N::Signed(1)) == PluralCategory::One);
    CHECK(CultureRulesTestCardinal("ru", N::Signed(2)) == PluralCategory::Few);
    CHECK(CultureRulesTestCardinal("ru", N::Signed(5)) == PluralCategory::Many);
    CHECK(CultureRulesTestCardinal("ru", N::Signed(21)) == PluralCategory::One);
    CHECK(CultureRulesTestCardinal("ru", N::Signed(11)) == PluralCategory::Many);
    CHECK(CultureRulesTestCardinal("ru", N::Real(1.5)) == PluralCategory::Other);
    CHECK(CultureRulesTestCardinal("ru", N::Signed(-21)) == PluralCategory::One);
    // 정수부가 uint64를 넘으면 i는 포화하고 나머지는 끝 18자리로 본다(10^20 → i % 10 = 0 → many).
    CHECK(CultureRulesTestCardinal("ru", N::Real(1e20)) == PluralCategory::Many);

    CHECK(CultureRulesTestCardinal("ar", N::Signed(0)) == PluralCategory::Zero);
    CHECK(CultureRulesTestCardinal("ar", N::Signed(1)) == PluralCategory::One);
    CHECK(CultureRulesTestCardinal("ar", N::Signed(2)) == PluralCategory::Two);
    CHECK(CultureRulesTestCardinal("ar", N::Signed(3)) == PluralCategory::Few);
    CHECK(CultureRulesTestCardinal("ar", N::Signed(11)) == PluralCategory::Many);
    CHECK(CultureRulesTestCardinal("ar", N::Signed(100)) == PluralCategory::Other);
    constexpr PluralCategory All[] = {PluralCategory::Zero, PluralCategory::One,
                                      PluralCategory::Two,  PluralCategory::Few,
                                      PluralCategory::Many, PluralCategory::Other};
    auto arabic = CultureRulesTestFind("ar");
    REQUIRE(arabic);
    CHECK(CultureRulesTestSameCategories(arabic.Value().CardinalCategories(), All));

    // fr: one은 i = 0..1(0·1·1.5), many는 e = 0이어도 백만 단위(1000000)다.
    CHECK(CultureRulesTestCardinal("fr", N::Signed(0)) == PluralCategory::One);
    CHECK(CultureRulesTestCardinal("fr", N::Real(1.5)) == PluralCategory::One);
    CHECK(CultureRulesTestCardinal("fr", N::Signed(2)) == PluralCategory::Other);
    CHECK(CultureRulesTestCardinal("fr", N::Signed(1000000)) == PluralCategory::Many);
    CHECK(CultureRulesTestCardinal("fr", N::Signed(1000001)) == PluralCategory::Other);

    // en: 보이는 값으로 고른다(1.0을 소수 1자리로 보이면 other).
    CHECK(CultureRulesTestCardinal("en", N::Signed(1)) == PluralCategory::One);
    CHECK(CultureRulesTestCardinal("en", N::Real(1.0)) == PluralCategory::One);
    CHECK(CultureRulesTestCardinal("en", CultureRulesTestReal(1.0, 1, 3)) == PluralCategory::Other);
    CHECK(CultureRulesTestCardinal("en", N::Real(0.9996)) == PluralCategory::One);
    CHECK(CultureRulesTestCardinal("en", N::Real(platform::PlatformMath::Infinity<double>())) ==
          PluralCategory::Other);

    // pt는 0도 one, pt-PT는 아니다. 복수 규칙은 subtag 떼기로 찾으므로(parentLocales 없음 — ICU
    // PluralRules와 같다) pt-AO는 pt 규칙이다(숫자 표기는 부모 pt-PT를 따른다).
    CHECK(CultureRulesTestCardinal("pt", N::Signed(0)) == PluralCategory::One);
    CHECK(CultureRulesTestCardinal("pt-PT", N::Signed(0)) == PluralCategory::Other);
    CHECK(CultureRulesTestCardinal("pt-AO", N::Signed(0)) == PluralCategory::One);
    // pt-AO 숫자 데이터는 자기 것(묶음 NBSP, 최소 묶음 1)이고 pt-PT는 최소 묶음 2다.
    CHECK(CultureRulesTestShows("pt-AO", N::Signed(1234),
                                "1\xC2\xA0"
                                "234"));
    CHECK(CultureRulesTestShows("pt-PT", N::Signed(1234), "1234"));
    CHECK(CultureRulesTestShows("pt", N::Signed(1234), "1.234"));

    // 기본이 아닌 문자 체계도 마지막에 언어 규칙을 찾는다(root로 떨어지지 않는다).
    CHECK(CultureRulesTestCardinal("hi-Latn", N::Signed(1)) == PluralCategory::One);
    CHECK(CultureRulesTestCardinal("az-Cyrl", N::Signed(1)) == PluralCategory::One);
    CHECK(CultureRulesTestCardinal("pa-Arab", N::Signed(0)) == PluralCategory::One);
    CHECK(CultureRulesTestCardinal("pt-BR", N::Signed(0)) == PluralCategory::One);

    // CLDR에 기수 규칙이 없는 언어(qu)는 root(other만)다.
    CHECK(CultureRulesTestCardinal("qu", N::Signed(1)) == PluralCategory::Other);
}

TEST(CultureRules_OrdinalCategoriesFollowCldr) {
    using N = TextNumber;
    CHECK(CultureRulesTestOrdinal("en", N::Signed(1)) == PluralCategory::One);
    CHECK(CultureRulesTestOrdinal("en", N::Signed(2)) == PluralCategory::Two);
    CHECK(CultureRulesTestOrdinal("en", N::Signed(3)) == PluralCategory::Few);
    CHECK(CultureRulesTestOrdinal("en", N::Signed(4)) == PluralCategory::Other);
    CHECK(CultureRulesTestOrdinal("en", N::Signed(11)) == PluralCategory::Other);
    CHECK(CultureRulesTestOrdinal("en", N::Signed(12)) == PluralCategory::Other);
    CHECK(CultureRulesTestOrdinal("en", N::Signed(13)) == PluralCategory::Other);
    CHECK(CultureRulesTestOrdinal("en", N::Signed(21)) == PluralCategory::One);
    CHECK(CultureRulesTestOrdinal("en", N::Signed(101)) == PluralCategory::One);
    CHECK(CultureRulesTestOrdinal("ko", N::Signed(1)) == PluralCategory::Other);
    constexpr PluralCategory English[] = {PluralCategory::One, PluralCategory::Two,
                                          PluralCategory::Few, PluralCategory::Other};
    auto english = CultureRulesTestFind("en");
    REQUIRE(english);
    CHECK(CultureRulesTestSameCategories(english.Value().OrdinalCategories(), English));
}

TEST(CultureRules_FormatNumberFollowsCldrSymbolsAndGrouping) {
    using N = TextNumber;
    CHECK(CultureRulesTestShows("en", N::Real(1234.5), "1,234.5"));
    CHECK(CultureRulesTestShows("de", N::Real(1234.5), "1.234,5"));
    CHECK(CultureRulesTestShows("hi", N::Signed(1234567), "12,34,567"));
    // es는 최소 묶음 2자리다(4자리는 묶지 않는다).
    CHECK(CultureRulesTestShows("es", N::Signed(1234), "1234"));
    CHECK(CultureRulesTestShows("es", N::Signed(12345), "12.345"));
    // fr 묶음은 NNBSP(U+202F), sv 음수는 U+2212다.
    CHECK(CultureRulesTestShows("fr", N::Signed(12345),
                                "12\xE2\x80\xAF"
                                "345"));
    CHECK(CultureRulesTestShows("sv", N::Signed(-5),
                                "\xE2\x88\x92"
                                "5"));
    // ar는 arab 숫자와 기호(ALM + 하이픈 음수)다. ar-MA는 latn이다.
    CHECK(
        CultureRulesTestShows("ar", N::Real(-1234.5),
                              "\xD8\x9C-\xD9\xA1\xD9\xAC\xD9\xA2\xD9\xA3\xD9\xA4\xD9\xAB\xD9\xA5"));
    {
        auto moroccan = CultureRulesTestFind("ar-MA");
        REQUIRE(moroccan);
        SystemAllocator allocator;
        String out(allocator);
        moroccan.Value().FormatNumber(N::Signed(7), true, out);
        CHECK(out.View() == "7");
    }

    // NaN·무한대 기호, 묶음 끔, 큰 부호 없는 정수.
    CHECK(CultureRulesTestShows("en", N::Real(platform::PlatformMath::QuietNaN<double>()), "NaN"));
    CHECK(CultureRulesTestShows("en", N::Real(platform::PlatformMath::Infinity<double>()),
                                "\xE2\x88\x9E"));
    CHECK(CultureRulesTestShows("en", N::Real(-platform::PlatformMath::Infinity<double>()),
                                "-\xE2\x88\x9E"));
    CHECK(CultureRulesTestShows("en", N::Signed(1234567), "1234567", false));
    CHECK(CultureRulesTestShows("en", N::Unsigned(NumericLimits<uint64>::Max()),
                                "18,446,744,073,709,551,615"));

    // 소수 자리: min만큼 0을 두고 끝 0은 뗀다, 반올림해 0이 된 음수는 -0이다.
    CHECK(CultureRulesTestShows("en", CultureRulesTestReal(1.0, 1, 3), "1.0"));
    CHECK(CultureRulesTestShows("en", N::Real(2.50), "2.5"));
    CHECK(CultureRulesTestShows("en", N::Real(-0.0001), "-0"));
    CHECK(CultureRulesTestShows("en", CultureRulesTestReal(3.14159, 0, 5), "3.14159"));
    CHECK(CultureRulesTestShows("en", CultureRulesTestReal(2.5, 0, 0), "2"));
    TextNumber padded = N::Signed(3);
    padded.minFractionDigits = 2;
    CHECK(CultureRulesTestShows("en", padded, "3.00"));
}

TEST(CultureRules_FindWalksTheChainAndReportsMissingData) {
    auto taiwan = CultureRulesTestFind("zh-TW");
    auto traditional = CultureRulesTestFind("zh-Hant");
    REQUIRE(taiwan && traditional);
    CHECK(taiwan.Value() == traditional.Value());
    CHECK(CultureRulesTestFind("sr-Latn-ME"));
    CHECK(CultureRulesTestFind("ca-ES-valencia"));

    // 넣은 CLDR modern 범위 밖 언어(mt)는 NotFound, 표에 없는 언어(xx)는 Unsupported다.
    auto maltese = CultureRulesTestFind("mt");
    CHECK(!maltese && maltese.Error() == ErrorCode::NotFound);
    auto unknown = CultureRulesTestFind("xx");
    CHECK(!unknown && unknown.Error() == ErrorCode::Unsupported);
    auto pseudo = CultureRulesTestFind("en-XA");
    CHECK(!pseudo && pseudo.Error() == ErrorCode::InvalidArgument);
    auto empty = CultureRules::Find(CultureTag());
    CHECK(!empty && empty.Error() == ErrorCode::InvalidArgument);
}

TEST(CultureRules_RootIsTheCldrRoot) {
    const CultureRules root = CultureRules::Root();
    CHECK(root == CultureRules::Root());
    CHECK(root.Cardinal(TextNumber::Signed(1)) == PluralCategory::Other);
    CHECK(root.Ordinal(TextNumber::Signed(1)) == PluralCategory::Other);
    CHECK(root.CardinalCategories().Size() == 1 && root.OrdinalCategories().Size() == 1);
    SystemAllocator allocator;
    String out(allocator);
    root.FormatNumber(TextNumber::Real(-1234.5), true, out);
    CHECK(out.View() == "-1,234.5");
}

} // namespace rocks
