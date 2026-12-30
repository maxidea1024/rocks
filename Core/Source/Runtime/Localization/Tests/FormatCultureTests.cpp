#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Time/DateTime.h>
#include <Core/Time/TimeSpan.h>
#include <Localization/CultureRules.h>
#include <Localization/CultureTag.h>
#include <Localization/Loc.h>
#include <Localization/TextContext.h>
#include <Localization/TextCurrency.h>
#include <Localization/TextWallClock.h>
#include <Platform/Fatal.h>
#include <TestSupport/Test.h>

// 서식 언어 시험이다(Docs/Design/Localization 8.8절 LZ10a, 10장 서식 언어 행): 표기는 서식 언어,
// 복수형·서수·조사는 화면 언어를 따른다.
namespace rocks {

namespace {

constexpr TextLiteral FormatCultureTestCount =
    Loc("FormatCultureTest.Count",
        "{Count, plural, one {# one} few {# few} many {# many} other {# other}}");
constexpr TextLiteral FormatCultureTestPlace = Loc(
    "FormatCultureTest.Place", "{Place, selectordinal, one {#st} two {#nd} few {#rd} other {#th}}");
constexpr TextLiteral FormatCultureTestValues =
    Loc("FormatCultureTest.Values",
        "{Value}|{Rate, number, percent}|{Price, number, currency}|{Time, duration}");
constexpr TextLiteral FormatCultureTestDates =
    Loc("FormatCultureTest.Dates", "{When, date, medium}|{When, time, short}|{When, date, ::MMMM}");
constexpr TextLiteral FormatCultureTestJosa =
    Loc("FormatCultureTest.Josa", "{Count}{Count, josa, \xEC\x9D\x84}");

CultureTag FormatCultureTestTag(StringView culture) noexcept {
    auto tag = CultureTag::Parse(culture);
    if (!tag) {
        platform::Fatal("The test culture is not valid");
    }

    return tag.Value();
}

CultureRules FormatCultureTestRules(StringView culture) noexcept {
    auto found = CultureRules::Find(FormatCultureTestTag(culture));
    if (!found) {
        platform::Fatal("The test culture has no rules");
    }

    return found.Value();
}

// 화면 언어 culture, 서식 언어 formats의 빈 사슬 문맥이다.
TextContextSnapshot FormatCultureTestContext(StringView culture, StringView formats) noexcept {
    auto made = TextContextSnapshot::Create(FormatCultureTestTag(culture),
                                            FormatCultureTestTag(formats), {}, nullptr);
    if (!made) {
        platform::Fatal("The test text context could not be created");
    }

    return Move(made.Value());
}

bool FormatCultureTestShows(const Text& text, const TextContextSnapshot& context,
                            StringView expected) {
    auto resolved = ResolveText(text, context);
    CHECK(resolved);
    return resolved && resolved.Value().value.View() == expected;
}

Text FormatCultureTestValuesText() noexcept {
    auto price = TextCurrency::TryFromAmount(1234.5, "EUR");
    if (!price) {
        platform::Fatal("The test amount is not valid");
    }

    return FormatCultureTestValues.Format(
        {{"Value", 1234.5},
         {"Rate", 0.25},
         {"Price", price.Value()},
         {"Time", TimeSpan::FromTicks(3723 * TimeSpan::TicksPerSecond)}});
}

Text FormatCultureTestDatesText() noexcept {
    auto when = DateTime::TryFromDate(2026, 12, 24, 19, 17, 5);
    if (!when) {
        platform::Fatal("The test time is not valid");
    }

    return FormatCultureTestDates.Format({{"When", TextWallClock{when.Value()}}});
}

} // namespace

TEST(FormatCulture_FormatsFollowTheFormatCulture) {
    const Text values = FormatCultureTestValuesText();
    const TextContextSnapshot german = FormatCultureTestContext("en", "de");
    CHECK(FormatCultureTestShows(values, german,
                                 "1.234,5|25\xC2\xA0%|1.234,50\xC2\xA0\xE2\x82\xAC|1:02:03"));
    CHECK(FormatCultureTestShows(values, FormatCultureTestContext("de", "en"),
                                 "1,234.5|25%|\xE2\x82\xAC"
                                 "1,234.50|1:02:03"));
    const Text dates = FormatCultureTestDatesText();
    CHECK(FormatCultureTestShows(dates, german, "24.12.2026|19:17|Dezember"));
    CHECK(FormatCultureTestShows(dates, FormatCultureTestContext("de", "en"),
                                 "Dec 24, 2026|7:17\xE2\x80\xAFPM|December"));
    // 숫자 체계도 서식 언어의 것이다("١٬٢٣٤").
    CHECK(FormatCultureTestShows(FormatCultureTestCount.Format({{"Count", 1234}}),
                                 FormatCultureTestContext("en", "ar-EG"),
                                 "\xD9\xA1\xD9\xAC\xD9\xA2\xD9\xA3\xD9\xA4 other"));
    // 복수형·조사가 없는 문구는 모든 표기 종류가 서식 언어를 화면 언어로 고른 것과 같다.
    const Text* const texts[] = {&values, &dates};
    for (const Text* text : texts) {
        auto expected = ResolveText(*text, FormatCultureTestContext("ar-EG", "ar-EG"));
        auto english = ResolveText(*text, FormatCultureTestContext("en", "en"));
        REQUIRE(expected && english);
        CHECK(expected.Value().value.View() != english.Value().value.View());
        CHECK(FormatCultureTestShows(*text, FormatCultureTestContext("en", "ar-EG"),
                                     expected.Value().value.View()));
    }
}

TEST(FormatCulture_PluralsAndJosaFollowTheTextCulture) {
    const TextContextSnapshot russian = FormatCultureTestContext("ru", "en");
    CHECK(FormatCultureTestShows(FormatCultureTestCount.Format({{"Count", 1}}), russian, "1 one"));
    CHECK(FormatCultureTestShows(FormatCultureTestCount.Format({{"Count", 3}}), russian, "3 few"));
    CHECK(FormatCultureTestShows(FormatCultureTestCount.Format({{"Count", 12345}}), russian,
                                 "12,345 many"));
    // 반대로 고르면 영어 복수형에 러시아 표기다(묶음은 NBSP).
    CHECK(FormatCultureTestShows(FormatCultureTestCount.Format({{"Count", 12345}}),
                                 FormatCultureTestContext("en", "ru"),
                                 "12\xC2\xA0"
                                 "345 other"));
    CHECK(FormatCultureTestShows(FormatCultureTestPlace.Format({{"Place", 1002}}),
                                 FormatCultureTestContext("en", "de"), "1.002nd"));

    // 조사는 표기가 아니라 값의 소리다(천 — 받침, 이 — 받침 없음).
    const TextContextSnapshot korean = FormatCultureTestContext("ko", "de");
    CHECK(FormatCultureTestShows(FormatCultureTestJosa.Format({{"Count", 1000}}), korean,
                                 "1.000\xEC\x9D\x84"));
    CHECK(FormatCultureTestShows(FormatCultureTestJosa.Format({{"Count", 1002}}), korean,
                                 "1.002\xEB\xA5\xBC"));
    CHECK(FormatCultureTestShows(FormatCultureTestJosa.Format({{"Count", 1000}}),
                                 FormatCultureTestContext("ko", "ar-EG"),
                                 "\xD9\xA1\xD9\xAC\xD9\xA0\xD9\xA0\xD9\xA0\xEC\x9D\x84"));
}

TEST(FormatCulture_ContextCarriesBothCultures) {
    const TextContextSnapshot mixed = FormatCultureTestContext("ru", "en_gb");
    CHECK(mixed.Culture() == StringView("ru"));
    CHECK(mixed.FormatCulture() == StringView("en-GB"));
    CHECK(mixed.Rules() ==
          FormatCultureTestRules("ru").WithFormatsOf(FormatCultureTestRules("en-GB")));
    CHECK(!mixed.UsesRootNumbers());

    // 고르지 않으면 화면 언어와 같다.
    auto followed =
        TextContextSnapshot::Create(FormatCultureTestTag("ru"), CultureTag(), {}, nullptr);
    REQUIRE(followed);
    CHECK(followed.Value().FormatCulture() == StringView("ru"));
    CHECK(followed.Value().Rules() == FormatCultureTestRules("ru"));
    auto plain = TextContextSnapshot::Create(FormatCultureTestTag("ru"), {});
    REQUIRE(plain);
    CHECK(plain.Value().FormatCulture() == StringView("ru"));
    CHECK(TextContextSnapshot::Source().FormatCulture() == SourceTextCulture);
    CHECK(TextContextSnapshot().FormatCulture().IsEmpty());

    // root 표기는 서식 언어의 것이다(mt는 넣은 CLDR 숫자 데이터 밖).
    CHECK(FormatCultureTestContext("en", "mt").UsesRootNumbers());
    CHECK(!FormatCultureTestContext("mt", "en").UsesRootNumbers());
    CHECK(FormatCultureTestContext("mt", "en").Rules().Cardinal(TextNumber::Signed(2)) ==
          PluralCategory::Two);
}

TEST(FormatCulture_PseudoTextMayUseAFormatCulture) {
    const CultureTag pseudo = FormatCultureTestTag("pseudo");
    // 표기가 없는 태그는 서식 언어가 될 수 없다.
    for (const StringView name : {StringView("pseudo"), StringView("en-XA")}) {
        auto rejected = TextContextSnapshot::Create(FormatCultureTestTag("en"),
                                                    FormatCultureTestTag(name), {}, nullptr);
        CHECK(!rejected && rejected.Error() == ErrorCode::InvalidArgument);
    }

    auto made = TextContextSnapshot::Create(pseudo, FormatCultureTestTag("de"), {}, nullptr);
    if (IsReleaseBuild) {
        CHECK(!made && made.Error() == ErrorCode::Unsupported);
        return;
    }

    REQUIRE(made);
    CHECK(made.Value().IsPseudo());
    CHECK(made.Value().FormatCulture() == StringView("de"));
    CHECK(made.Value().Rules() ==
          FormatCultureTestRules(SourceTextCulture).WithFormatsOf(FormatCultureTestRules("de")));
    auto plain = TextContextSnapshot::Create(pseudo, {});
    REQUIRE(plain);
    CHECK(plain.Value().FormatCulture() == SourceTextCulture);
}

TEST(FormatCulture_RulesCombineForEveryPair) {
    constexpr StringView cultures[] = {"en",    "ko", "ru", "ar-EG", "ar-AE", "de-CH", "hi",
                                       "pt-AO", "pl", "he", "fr-CA", "bn",    "ja",    "cy"};
    SystemAllocator allocator;
    for (const StringView text : cultures) {
        const CultureRules plurals = FormatCultureTestRules(text);
        for (const StringView format : cultures) {
            const CultureRules formats = FormatCultureTestRules(format);
            const CultureRules mixed = plurals.WithFormatsOf(formats);
            CHECK(mixed.WithFormatsOf(plurals) == plurals);
            CHECK(formats.WithFormatsOf(mixed) == formats);
            for (int64 number = 0; number < 120; ++number) {
                const TextNumber value = TextNumber::Signed(number * 37);
                CHECK(mixed.Cardinal(value) == plurals.Cardinal(value));
                CHECK(mixed.Ordinal(value) == plurals.Ordinal(value));
                String shown(allocator);
                String expected(allocator);
                mixed.FormatNumber(value, true, shown);
                formats.FormatNumber(value, true, expected);
                CHECK(shown.View() == expected.View());
            }
        }
    }
}

// 서식 언어 후보 목록이다: 겹치지 않고 정렬돼 있으며 모두 표기 데이터가 있다.
TEST(FormatCulture_ListsEveryFormattedCulture) {
    SystemAllocator allocator;
    Array<CultureTag> cultures(allocator);
    REQUIRE(CultureRules::ListCultures(cultures));
    CHECK(cultures.Size() > 400);
    for (usize index = 0; index < cultures.Size(); ++index) {
        CHECK(CultureRules::Find(cultures[index]));
        CHECK((index == 0 ||
               StringView::CompareBytes(cultures[index - 1].View(), cultures[index].View()) < 0));
    }

    // 대표 문자 체계만 줄인다.
    for (const StringView expected :
         {StringView("ko"), StringView("en"), StringView("en-GB"), StringView("zh"),
          StringView("zh-Hant"), StringView("zh-HK"), StringView("sr"), StringView("sr-Latn"),
          StringView("ca-ES-valencia")}) {
        bool listed = false;
        for (const CultureTag& culture : cultures) {
            listed = listed || culture.View() == expected;
        }

        CHECK(listed);
    }

    // 다시 불러도 같은 목록이다(먼저 비운다).
    const usize count = cultures.Size();
    REQUIRE(CultureRules::ListCultures(cultures));
    CHECK(cultures.Size() == count);
}

} // namespace rocks
