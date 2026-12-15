#include <Localization/CultureRules.h>
#include <Localization/CultureTag.h>
#include <Localization/Loc.h>
#include <Localization/TextContext.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>

// 해석의 언어 규칙 시험이다(Docs/Design/Localization 5.6절 "LZ4b 구현 규칙", 10장 언어 전환 재해석
// 행): 같은 Format Text를 언어 문맥마다 다시 풀면 숫자 표기와 복수 범주가 그 언어를 따르고, 문맥이
// 싣는 규칙(Rules·UsesRootNumbers)이 CultureRules::Find와 맞는다.
namespace rocks {

namespace {

constexpr TextLiteral TextResolveRulesTestCount =
    Loc("ResolveRulesTest.Count", "{Count, plural, =0 {zero!} one {# one} two {# two} few {# few} "
                                  "many {# many} other {# other}}");
constexpr TextLiteral TextResolveRulesTestPlace = Loc(
    "ResolveRulesTest.Place", "{Place, selectordinal, one {#st} two {#nd} few {#rd} other {#th}}");
constexpr TextLiteral TextResolveRulesTestExact =
    Loc("ResolveRulesTest.Exact", "{N, plural, =1 {exactly one} other {# left}}");
constexpr TextLiteral TextResolveRulesTestYear =
    Loc("ResolveRulesTest.Year", "{Year, number, ::group-off} / {Year}");
constexpr TextLiteral TextResolveRulesTestValue = Loc("ResolveRulesTest.Value", "{Value}");

// culture 언어의 빈 사슬 문맥이다(만들 수 없으면 시험 실패와 무효 문맥).
TextContextSnapshot TextResolveRulesTestContext(StringView culture) {
    auto tag = CultureTag::Parse(culture);
    CHECK(tag);
    if (!tag) {
        return TextContextSnapshot();
    }

    auto made = TextContextSnapshot::Create(tag.Value(), {});
    CHECK(made);
    return made ? Move(made.Value()) : TextContextSnapshot();
}

CultureRules TextResolveRulesTestFind(StringView culture) {
    auto tag = CultureTag::Parse(culture);
    CHECK(tag);
    if (!tag) {
        return CultureRules::Root();
    }

    auto found = CultureRules::Find(tag.Value());
    CHECK(found);
    return found ? found.Value() : CultureRules::Root();
}

// text를 context로 푼 글자가 expected인지다.
bool TextResolveRulesTestShows(const Text& text, const TextContextSnapshot& context,
                               StringView expected) {
    auto resolved = ResolveText(text, context);
    CHECK(resolved);
    if (!resolved) {
        return false;
    }

    return resolved.Value().value.View() == expected;
}

} // namespace

TEST(TextResolveRules_SameFormatTextFollowsEachCultureOnSwitch) {
    const TextContextSnapshot english = TextContextSnapshot::Source();
    const TextContextSnapshot russian = TextResolveRulesTestContext("ru");
    const TextContextSnapshot german = TextResolveRulesTestContext("de");
    const TextContextSnapshot arabic = TextResolveRulesTestContext("ar");
    const TextContextSnapshot korean = TextResolveRulesTestContext("ko");

    // 같은 이력을 언어마다 다시 푼다: 범주가 다시 골라지고 숫자 표기가 바뀐다.
    const Text twentyOne = TextResolveRulesTestCount.Format({{"Count", 21}});
    CHECK(TextResolveRulesTestShows(twentyOne, english, "21 other"));
    CHECK(TextResolveRulesTestShows(twentyOne, russian, "21 one"));
    CHECK(TextResolveRulesTestShows(twentyOne, korean, "21 other"));
    CHECK(TextResolveRulesTestShows(twentyOne, arabic, "\xD9\xA2\xD9\xA1 many"));

    const Text five = TextResolveRulesTestCount.Format({{"Count", 5}});
    CHECK(TextResolveRulesTestShows(five, russian, "5 many"));
    CHECK(TextResolveRulesTestShows(five, english, "5 other"));
    CHECK(TextResolveRulesTestShows(TextResolveRulesTestCount.Format({{"Count", 2}}), russian,
                                    "2 few"));
    CHECK(TextResolveRulesTestShows(TextResolveRulesTestCount.Format({{"Count", 3}}), arabic,
                                    "\xD9\xA3 few"));
    CHECK(TextResolveRulesTestShows(TextResolveRulesTestCount.Format({{"Count", 11}}), arabic,
                                    "\xD9\xA1\xD9\xA1 many"));
    CHECK(TextResolveRulesTestShows(TextResolveRulesTestCount.Format({{"Count", 1}}), english,
                                    "1 one"));
    CHECK(TextResolveRulesTestShows(TextResolveRulesTestCount.Format({{"Count", 1}}), korean,
                                    "1 other"));

    // 실수는 그 언어의 소수점·묶음으로 보이고 보이는 값으로 고른다.
    const Text real = TextResolveRulesTestCount.Format({{"Count", 1234.5}});
    CHECK(TextResolveRulesTestShows(real, english, "1,234.5 other"));
    CHECK(TextResolveRulesTestShows(real, german, "1.234,5 other"));
    CHECK(TextResolveRulesTestShows(real, russian,
                                    "1\xC2\xA0"
                                    "234,5 other"));

    // =0은 범주보다 먼저다(어느 언어든).
    const Text zero = TextResolveRulesTestCount.Format({{"Count", 0}});
    CHECK(TextResolveRulesTestShows(zero, russian, "zero!"));
    CHECK(TextResolveRulesTestShows(zero, arabic, "zero!"));

    // 서수는 언어의 서수 규칙이다(ko는 other만).
    const Text place = TextResolveRulesTestPlace.Format({{"Place", 22}});
    CHECK(TextResolveRulesTestShows(place, english, "22nd"));
    CHECK(TextResolveRulesTestShows(place, korean, "22th"));
}

TEST(TextResolveRules_ExactValueGroupOffAndSymbolsFollowTheContext) {
    const TextContextSnapshot russian = TextResolveRulesTestContext("ru");
    const TextContextSnapshot german = TextResolveRulesTestContext("de");
    const TextContextSnapshot swedish = TextResolveRulesTestContext("sv");

    // =N은 보이는 값이 정수일 때만 맞고 언어와 무관하다(1.0은 "1", 1.5는 아니다).
    CHECK(TextResolveRulesTestShows(TextResolveRulesTestExact.Format({{"N", 1}}), russian,
                                    "exactly one"));
    CHECK(TextResolveRulesTestShows(TextResolveRulesTestExact.Format({{"N", 1.0}}), russian,
                                    "exactly one"));
    CHECK(TextResolveRulesTestShows(TextResolveRulesTestExact.Format({{"N", 1.0004}}), german,
                                    "exactly one"));
    CHECK(TextResolveRulesTestShows(TextResolveRulesTestExact.Format({{"N", 1.5}}), german,
                                    "1,5 left"));

    // ::group-off는 그 언어에서도 묶지 않는다.
    CHECK(TextResolveRulesTestShows(TextResolveRulesTestYear.Format({{"Year", 12345}}), german,
                                    "12345 / 12.345"));

    // NaN·무한대는 그 언어의 기호다(ru NaN "не число", sv 음수 U+2212).
    CHECK(TextResolveRulesTestShows(
        TextResolveRulesTestValue.Format({{"Value", platform::PlatformMath::QuietNaN<double>()}}),
        russian, "\xD0\xBD\xD0\xB5\xC2\xA0\xD1\x87\xD0\xB8\xD1\x81\xD0\xBB\xD0\xBE"));
    CHECK(TextResolveRulesTestShows(
        TextResolveRulesTestValue.Format({{"Value", -platform::PlatformMath::Infinity<double>()}}),
        swedish, "\xE2\x88\x92\xE2\x88\x9E"));
}

TEST(TextResolveRules_ContextCarriesTheCultureRules) {
    // 문맥 규칙은 CultureRules::Find와 같다. 원문 문맥은 en 규칙이다.
    CHECK(TextResolveRulesTestContext("ru").Rules() == TextResolveRulesTestFind("ru"));
    CHECK(!TextResolveRulesTestContext("ru").UsesRootNumbers());
    CHECK(TextResolveRulesTestContext("pt-AO").Rules() == TextResolveRulesTestFind("pt-AO"));
    CHECK(TextContextSnapshot::Source().Rules() == TextResolveRulesTestFind(SourceTextCulture));
    CHECK(!TextContextSnapshot::Source().UsesRootNumbers());

    // CLDR 숫자 데이터가 없는 언어(mt — 넣은 modern 범위 밖)는 숫자가 root 표기이고 복수형은 그
    // 언어 규칙이며 그렇다고 알린다.
    const TextContextSnapshot maltese = TextResolveRulesTestContext("mt");
    CHECK(maltese.UsesRootNumbers());
    {
        auto tag = CultureTag::Parse("mt");
        REQUIRE(tag);
        auto plurals = CultureRules::FindWithRootNumbers(tag.Value());
        REQUIRE(plurals);
        CHECK(maltese.Rules() == plurals.Value());
        CHECK(!(maltese.Rules() == CultureRules::Root()));
    }

    CHECK(TextResolveRulesTestShows(TextResolveRulesTestCount.Format({{"Count", 1}}), maltese,
                                    "1 one"));
    CHECK(TextResolveRulesTestShows(TextResolveRulesTestCount.Format({{"Count", 2}}), maltese,
                                    "2 two"));
    CHECK(TextResolveRulesTestShows(TextResolveRulesTestCount.Format({{"Count", 3}}), maltese,
                                    "3 few"));
    CHECK(TextResolveRulesTestShows(TextResolveRulesTestCount.Format({{"Count", 11}}), maltese,
                                    "11 many"));
    CHECK(TextResolveRulesTestShows(TextResolveRulesTestCount.Format({{"Count", 1234}}), maltese,
                                    "1,234 other"));

    // 원문 언어의 다른 문자 체계(en-Dsrt — 숫자 사슬이 en-Latn에 닿지 않는다)도 숫자는 root
    // 표기이고 복수형은 subtag 떼기로 en 규칙이다.
    const TextContextSnapshot deseret = TextResolveRulesTestContext("en-Dsrt");
    CHECK(deseret.UsesRootNumbers());
    CHECK(TextResolveRulesTestShows(TextResolveRulesTestCount.Format({{"Count", 1}}), deseret,
                                    "1 one"));
    CHECK(TextResolveRulesTestShows(TextResolveRulesTestPlace.Format({{"Place", 22}}), deseret,
                                    "22nd"));

    // likely subtags 표에 없는 언어(xx)는 root다(TextService는 이 언어를 먼저 거부한다).
    const TextContextSnapshot unknown = TextResolveRulesTestContext("xx");
    CHECK(unknown.UsesRootNumbers());
    CHECK(unknown.Rules() == CultureRules::Root());

    // 무효 문맥은 root이고 root로 대신한 문맥이 아니다.
    const TextContextSnapshot invalid;
    CHECK(invalid.Rules() == CultureRules::Root());
    CHECK(!invalid.UsesRootNumbers());
}

TEST(TextResolveRules_FindWithRootNumbersKeepsPluralsAndReportsErrors) {
    // 숫자 데이터가 있는 언어에 부르면 숫자만 root로 바뀌고 복수형은 Find와 같다.
    auto russian = CultureTag::Parse("ru");
    REQUIRE(russian);
    auto rootNumbers = CultureRules::FindWithRootNumbers(russian.Value());
    REQUIRE(rootNumbers);
    CHECK(rootNumbers.Value().Cardinal(TextNumber::Signed(5)) == PluralCategory::Many);
    CHECK(rootNumbers.Value().Cardinal(TextNumber::Signed(21)) == PluralCategory::One);

    // 오류: 빈 태그·pseudo InvalidArgument, likely subtags 표에 없는 언어 Unsupported.
    auto empty = CultureRules::FindWithRootNumbers(CultureTag());
    CHECK(!empty && empty.Error() == ErrorCode::InvalidArgument);
    auto pseudoTag = CultureTag::Parse("en-XA");
    REQUIRE(pseudoTag);
    auto pseudo = CultureRules::FindWithRootNumbers(pseudoTag.Value());
    CHECK(!pseudo && pseudo.Error() == ErrorCode::InvalidArgument);
    auto unknownTag = CultureTag::Parse("xx");
    REQUIRE(unknownTag);
    auto unknown = CultureRules::FindWithRootNumbers(unknownTag.Value());
    CHECK(!unknown && unknown.Error() == ErrorCode::Unsupported);
}

TEST(TextResolveRules_FindForTextChoosesLikeTheContext) {
    // 숫자 데이터가 있으면 Find, 없으면 root 숫자에 그 언어 복수 규칙, 모르는 언어는 Root다.
    bool rootNumbers = true;
    auto korean = CultureRules::FindForText(CultureTag::Parse("ko").Value(), rootNumbers);
    REQUIRE(korean);
    CHECK(korean.Value() == TextResolveRulesTestFind("ko"));
    CHECK(!rootNumbers);

    auto maltese = CultureRules::FindForText(CultureTag::Parse("mt").Value(), rootNumbers);
    REQUIRE(maltese);
    CHECK(rootNumbers);
    CHECK(maltese.Value().Cardinal(TextNumber::Signed(2)) == PluralCategory::Two);
    CHECK(maltese.Value() == TextResolveRulesTestContext("mt").Rules());

    rootNumbers = false;
    auto unknown = CultureRules::FindForText(CultureTag::Parse("xx").Value(), rootNumbers);
    REQUIRE(unknown);
    CHECK(rootNumbers);
    CHECK(unknown.Value() == CultureRules::Root());

    // 빈 태그·pseudo는 InvalidArgument이고 rootNumbers는 그대로다.
    rootNumbers = false;
    auto empty = CultureRules::FindForText(CultureTag(), rootNumbers);
    CHECK(!empty && empty.Error() == ErrorCode::InvalidArgument);
    auto pseudo = CultureRules::FindForText(CultureTag::Parse("en-XA").Value(), rootNumbers);
    CHECK(!pseudo && pseudo.Error() == ErrorCode::InvalidArgument);
    CHECK(!rootNumbers);
}

TEST(TextResolveRules_PseudoContextUsesTheSourceCultureRules) {
    auto tag = CultureTag::Parse("en-XA");
    REQUIRE(tag);
    auto made = TextContextSnapshot::Create(tag.Value(), {});
    if (IsReleaseBuild) {
        CHECK(!made);
        return;
    }

    REQUIRE(made);
    const TextContextSnapshot& pseudo = made.Value();
    CHECK(pseudo.Rules() == TextResolveRulesTestFind(SourceTextCulture));
    CHECK(!pseudo.UsesRootNumbers());
    // 숫자 값은 바꾸지 않고 원문 언어 표기다(Invariant pattern이라 글자는 그대로).
    CHECK(TextResolveRulesTestShows(Invariant("{Count}").Format({{"Count", 1234567}}), pseudo,
                                    "1,234,567"));
}

} // namespace rocks
