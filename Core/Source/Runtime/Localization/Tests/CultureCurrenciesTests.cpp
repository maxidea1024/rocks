#include "../Private/CldrCurrencies.generated.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Base/NumericLimits.h>
#include <Core/Time/DateTime.h>
#include <Core/Time/TimeSpan.h>
#include <Localization/CodeTextId.h>
#include <Localization/CultureRules.h>
#include <Localization/CultureTag.h>
#include <Localization/Loc.h>
#include <Localization/TextContext.h>
#include <Localization/TextCurrency.h>
#include <Platform/Fatal.h>
#include <TestSupport/Test.h>
#include "TextContextTestSupport.h"

// 기간과 통화 시험이다(Docs/Design/Localization 5.8절, 10장 기간·통화 행). 기대 글자는 CLDR 49
// 원본(numbers.json·currencies.json)의 패턴과 기호를 손으로 편 것이다.
namespace rocks {

namespace {

constexpr TextLiteral CultureCurrenciesTestTook =
    Loc("CultureCurrenciesTest.Took", "Took {Time, duration}");
constexpr TextLiteral CultureCurrenciesTestTime = Loc("CultureCurrenciesTest.Time", "{Time}");
constexpr TextLiteral CultureCurrenciesTestTimeSelected =
    Loc("CultureCurrenciesTest.TimeSelected", "{Time}");
constexpr TextLiteral CultureCurrenciesTestPrice =
    Loc("CultureCurrenciesTest.Price", "{Price, number, currency} {Price}");
constexpr TextLiteral CultureCurrenciesTestPlain = Loc("CultureCurrenciesTest.Plain", "{Price}");
constexpr TextLiteral CultureCurrenciesTestPriceSelected =
    Loc("CultureCurrenciesTest.PriceSelected", "{Price}");
constexpr TextLiteral CultureCurrenciesTestAny = Loc("CultureCurrenciesTest.Any", "{Count} {Name}");
constexpr TextLiteral CultureCurrenciesTestJosa =
    Loc("CultureCurrenciesTest.Josa", "{Time, duration}{Time, josa, \xEC\x9D\x84} "
                                      "{Price, number, currency}{Price, josa, \xEC\x9D\x84}");

CultureRules CultureCurrenciesTestRules(StringView culture) noexcept {
    auto tag = CultureTag::Parse(culture);
    if (!tag) {
        platform::Fatal("The test culture is not valid");
    }

    auto found = CultureRules::Find(tag.Value());
    if (!found) {
        platform::Fatal("The test culture has no rules");
    }

    return found.Value();
}

constexpr TimeSpan CultureCurrenciesTestSeconds(int64 seconds) noexcept {
    return TimeSpan::FromTicks(seconds * TimeSpan::TicksPerSecond);
}

TextCurrency CultureCurrenciesTestAmount(double amount, StringView code) noexcept {
    auto made = TextCurrency::TryFromAmount(amount, code);
    if (!made) {
        platform::Fatal("The test amount is not valid");
    }

    return made.Value();
}

TextCurrency CultureCurrenciesTestUnits(int64 units, uint8 unitDigits, StringView code) noexcept {
    auto made = TextCurrency::TryFromMinorUnits(units, unitDigits, code);
    if (!made) {
        platform::Fatal("The test amount is not valid");
    }

    return made.Value();
}

bool CultureCurrenciesTestDurationShows(StringView culture, TimeSpan span, StringView expected) {
    SystemAllocator allocator;
    String out(allocator);
    CultureCurrenciesTestRules(culture).FormatDuration(span, out);
    return out.View() == expected;
}

bool CultureCurrenciesTestAmountShows(StringView culture, double amount, StringView code,
                                      StringView expected) {
    SystemAllocator allocator;
    String out(allocator);
    CultureCurrenciesTestRules(culture).FormatCurrency(CultureCurrenciesTestAmount(amount, code),
                                                       out);
    return out.View() == expected;
}

bool CultureCurrenciesTestUnitsShow(int64 units, uint8 unitDigits, StringView code,
                                    StringView expected) {
    SystemAllocator allocator;
    String out(allocator);
    CultureCurrenciesTestRules("en").FormatCurrency(
        CultureCurrenciesTestUnits(units, unitDigits, code), out);
    return out.View() == expected;
}

TextContextSnapshot CultureCurrenciesTestContext(StringView culture) noexcept {
    auto made = TextContextSnapshot::Create(CultureTag::Parse(culture).Value(), {});
    if (!made) {
        platform::Fatal("The test text context could not be created");
    }

    return Move(made.Value());
}

bool CultureCurrenciesTestShows(const Text& text, const TextContextSnapshot& context,
                                StringView expected) {
    auto resolved = ResolveText(text, context);
    CHECK(resolved);
    return resolved && resolved.Value().value.View() == expected;
}

} // namespace

TEST(CultureCurrencies_DurationFollowsTheCulture) {
    CHECK(CultureCurrenciesTestDurationShows("en", CultureCurrenciesTestSeconds(0), "0:00"));
    CHECK(CultureCurrenciesTestDurationShows("en", CultureCurrenciesTestSeconds(59), "0:59"));
    CHECK(CultureCurrenciesTestDurationShows("en", CultureCurrenciesTestSeconds(60), "1:00"));
    CHECK(CultureCurrenciesTestDurationShows("en", CultureCurrenciesTestSeconds(3599), "59:59"));
    CHECK(CultureCurrenciesTestDurationShows("en", CultureCurrenciesTestSeconds(3600), "1:00:00"));
    CHECK(CultureCurrenciesTestDurationShows("en", CultureCurrenciesTestSeconds(3723), "1:02:03"));
    CHECK(
        CultureCurrenciesTestDurationShows("en", CultureCurrenciesTestSeconds(90000), "25:00:00"));
    CHECK(CultureCurrenciesTestDurationShows("en", CultureCurrenciesTestSeconds(4442706),
                                             "1,234:05:06"));
    CHECK(CultureCurrenciesTestDurationShows("en", CultureCurrenciesTestSeconds(-90), "-1:30"));
    CHECK(CultureCurrenciesTestDurationShows("da", CultureCurrenciesTestSeconds(3723), "1.02.03"));
    CHECK(CultureCurrenciesTestDurationShows("da", CultureCurrenciesTestSeconds(4442706),
                                             "1.234.05.06"));
    CHECK(CultureCurrenciesTestDurationShows("fi", CultureCurrenciesTestSeconds(-90),
                                             "\xE2\x88\x92"
                                             "1.30"));
    // ar-AE는 라틴 숫자, ar-EG(ar의 대표 지역)는 아랍 숫자다.
    CHECK(
        CultureCurrenciesTestDurationShows("ar-AE", CultureCurrenciesTestSeconds(3723), "1:02:03"));
    CHECK(CultureCurrenciesTestDurationShows("ar-EG", CultureCurrenciesTestSeconds(3723),
                                             "\xD9\xA1:\xD9\xA0\xD9\xA2:\xD9\xA0\xD9\xA3"));
    CHECK(CultureCurrenciesTestDurationShows("ar-EG", CultureCurrenciesTestSeconds(-90),
                                             "\xD8\x9C-\xD9\xA1:\xD9\xA3\xD9\xA0"));
    CHECK(CultureCurrenciesTestDurationShows(
        "bn", CultureCurrenciesTestSeconds(3723),
        "\xE0\xA7\xA7:\xE0\xA7\xA6\xE0\xA7\xA8:\xE0\xA7\xA6\xE0\xA7\xA9"));
}

TEST(CultureCurrencies_DurationDropsPartsOfASecond) {
    constexpr int64 Half = TimeSpan::TicksPerSecond / 2;
    CHECK(CultureCurrenciesTestDurationShows("en", TimeSpan::FromTicks(Half), "0:00"));
    // 버려서 0이 되면 부호가 없다.
    CHECK(CultureCurrenciesTestDurationShows("en", TimeSpan::FromTicks(-Half), "0:00"));
    CHECK(CultureCurrenciesTestDurationShows(
        "en", TimeSpan::FromTicks(60 * TimeSpan::TicksPerSecond - 1), "0:59"));
    CHECK(CultureCurrenciesTestDurationShows(
        "en", TimeSpan::FromTicks(-3 * TimeSpan::TicksPerSecond - Half), "-0:03"));
    CHECK(CultureCurrenciesTestDurationShows("en", TimeSpan::FromTicks(NumericLimits<int64>::Max()),
                                             "256,204,778:48:05"));
    CHECK(CultureCurrenciesTestDurationShows(
        "en", TimeSpan::FromTicks(NumericLimits<int64>::Lowest()), "-256,204,778:48:05"));
}

TEST(CultureCurrencies_AmountFollowsTheCulturePattern) {
    CHECK(CultureCurrenciesTestAmountShows("en", 1234.56, "USD", "$1,234.56"));
    CHECK(CultureCurrenciesTestAmountShows("en", -1234.56, "USD", "-$1,234.56"));
    CHECK(CultureCurrenciesTestAmountShows("en-CA", 1234.56, "USD", "US$1,234.56"));
    CHECK(CultureCurrenciesTestAmountShows("en-CA", -1234.56, "USD", "-US$1,234.56"));
    CHECK(CultureCurrenciesTestAmountShows("ko", 1234.56, "USD", "US$1,234.56"));
    CHECK(CultureCurrenciesTestAmountShows("ko", -1234.56, "USD", "-US$1,234.56"));
    CHECK(CultureCurrenciesTestAmountShows("ja", 1234.56, "USD", "$1,234.56"));
    CHECK(CultureCurrenciesTestAmountShows("ja", -1234.56, "USD", "-$1,234.56"));
    CHECK(CultureCurrenciesTestAmountShows("de", 1234.56, "EUR", "1.234,56\xC2\xA0\xE2\x82\xAC"));
    CHECK(CultureCurrenciesTestAmountShows("de", -1234.56, "EUR", "-1.234,56\xC2\xA0\xE2\x82\xAC"));
    CHECK(CultureCurrenciesTestAmountShows("de-AT", 1234.56, "EUR",
                                           "\xE2\x82\xAC\xC2\xA0"
                                           "1.234,56"));
    CHECK(CultureCurrenciesTestAmountShows("de-AT", -1234.56, "EUR",
                                           "-\xE2\x82\xAC\xC2\xA0"
                                           "1.234,56"));
    CHECK(CultureCurrenciesTestAmountShows("de-CH", 1234.56, "CHF",
                                           "CHF\xC2\xA0"
                                           "1'234.56"));
    CHECK(CultureCurrenciesTestAmountShows("de-CH", -1234.56, "CHF", "CHF-1'234.56"));
    CHECK(CultureCurrenciesTestAmountShows("fr-CH", 1234.56, "CHF",
                                           "1'234.56\xC2\xA0"
                                           "CHF"));
    CHECK(CultureCurrenciesTestAmountShows("fr-CH", -1234.56, "CHF",
                                           "-1'234.56\xC2\xA0"
                                           "CHF"));
    CHECK(CultureCurrenciesTestAmountShows("nl", 1234.56, "EUR",
                                           "\xE2\x82\xAC\xC2\xA0"
                                           "1.234,56"));
    CHECK(CultureCurrenciesTestAmountShows("nl", -1234.56, "EUR", "\xE2\x82\xAC\xC2\xA0-1.234,56"));
    CHECK(CultureCurrenciesTestAmountShows("hi", 1234.56, "INR",
                                           "\xE2\x82\xB9"
                                           "1,234.56"));
    CHECK(CultureCurrenciesTestAmountShows("hi", -1234.56, "INR",
                                           "-\xE2\x82\xB9"
                                           "1,234.56"));
    CHECK(CultureCurrenciesTestAmountShows("ar-AE", 1234.56, "USD",
                                           "\xE2\x80\x8F"
                                           "1,234.56\xC2\xA0US$"));
    CHECK(CultureCurrenciesTestAmountShows("ar-AE", -1234.56, "USD",
                                           "\xE2\x80\x8F\xE2\x80\x8E-1,234.56\xC2\xA0US$"));
    CHECK(CultureCurrenciesTestAmountShows("he", 1234.56, "ILS",
                                           "\xE2\x80\x8F"
                                           "1,234.56\xC2\xA0\xE2\x80\x8F\xE2\x82\xAA"));
    CHECK(CultureCurrenciesTestAmountShows(
        "he", -1234.56, "ILS",
        "\xE2\x80\x8F\xE2\x80\x8E-1,234.56\xC2\xA0\xE2\x80\x8F\xE2\x82\xAA"));
    CHECK(CultureCurrenciesTestAmountShows(
        "ar-EG", 1234.56, "USD",
        "\xE2\x80\x8F\xD9\xA1\xD9\xAC\xD9\xA2\xD9\xA3\xD9\xA4\xD9\xAB\xD9\xA5\xD9\xA6\xC2\xA0US$"));
    CHECK(CultureCurrenciesTestAmountShows(
        "ar-EG", -1234.56, "USD",
        "\xD8\x9C-"
        "\xE2\x80\x8F\xD9\xA1\xD9\xAC\xD9\xA2\xD9\xA3\xD9\xA4\xD9\xAB\xD9\xA5\xD9\xA6\xC2\xA0US$"));
    CHECK(CultureCurrenciesTestAmountShows(
        "bn", 1234.56, "USD",
        "\xE0\xA7\xA7,\xE0\xA7\xA8\xE0\xA7\xA9\xE0\xA7\xAA.\xE0\xA7\xAB\xE0\xA7\xAC\xC2\xA0US$"));
    CHECK(CultureCurrenciesTestAmountShows(
        "bn", -1234.56, "USD",
        "-\xE0\xA7\xA7,\xE0\xA7\xA8\xE0\xA7\xA9\xE0\xA7\xAA.\xE0\xA7\xAB\xE0\xA7\xAC\xC2\xA0US$"));
}

TEST(CultureCurrencies_OneCurrencyCanHaveItsOwnForm) {
    CHECK(CultureCurrenciesTestAmountShows("hi", 1234567.5, "INR",
                                           "\xE2\x82\xB9"
                                           "12,34,567.50"));
    CHECK(CultureCurrenciesTestAmountShows("en-150", 10.0, "EUR",
                                           "\xE2\x82\xAC"
                                           "10.00"));
    CHECK(CultureCurrenciesTestAmountShows("en-150", 10.0, "USD", "10.00\xC2\xA0US$"));
    CHECK(CultureCurrenciesTestAmountShows("en-CH", 10.0, "EUR",
                                           "\xE2\x82\xAC"
                                           "10.00"));
    CHECK(CultureCurrenciesTestAmountShows("en-CH", 10.0, "USD",
                                           "US$\xC2\xA0"
                                           "10.00"));
    CHECK(CultureCurrenciesTestAmountShows("pt-CV", 20.5, "CVE", "20$50\xC2\xA0\xE2\x80\x8B"));
    CHECK(CultureCurrenciesTestAmountShows("pt-CV", 20.5, "EUR", "20,50\xC2\xA0\xE2\x82\xAC"));
}

TEST(CultureCurrencies_DigitsAndSymbolsBelongToTheCurrency) {
    CHECK(CultureCurrenciesTestAmountShows("en", 1234.0, "JPY",
                                           "\xC2\xA5"
                                           "1,234"));
    CHECK(CultureCurrenciesTestAmountShows("ja", 1234.0, "JPY",
                                           "\xEF\xBF\xA5"
                                           "1,234"));
    CHECK(CultureCurrenciesTestAmountShows("ko", 500.0, "KRW",
                                           "\xE2\x82\xA9"
                                           "500"));
    CHECK(CultureCurrenciesTestAmountShows("en", 2.5, "JPY",
                                           "\xC2\xA5"
                                           "2"));
    CHECK(CultureCurrenciesTestAmountShows("en", 3.5, "JPY",
                                           "\xC2\xA5"
                                           "4"));
    CHECK(CultureCurrenciesTestAmountShows("en", 1.2345, "KWD",
                                           "KWD\xC2\xA0"
                                           "1.234"));
    CHECK(CultureCurrenciesTestAmountShows("en", 1.0, "CHF",
                                           "CHF\xC2\xA0"
                                           "1.00"));
    CHECK(CultureCurrenciesTestAmountShows("en", -1.0, "CHF",
                                           "-CHF\xC2\xA0"
                                           "1.00"));
    CHECK(CultureCurrenciesTestAmountShows("en", 1.0, "QQQ",
                                           "QQQ\xC2\xA0"
                                           "1.00"));
    CHECK(CultureCurrenciesTestAmountShows("ko", 1.0, "CVE",
                                           "CVE\xC2\xA0"
                                           "1.00"));
    CHECK(CultureCurrenciesTestAmountShows("de", 1.0, "QQQ", "1,00\xC2\xA0QQQ"));
    CHECK(CultureCurrenciesTestAmountShows("da", 1.0, "USD", "1,00\xC2\xA0USD"));
}

TEST(CultureCurrencies_MinorUnitsStayExact) {
    CHECK(CultureCurrenciesTestUnitsShow(1099, 2, "USD", "$10.99"));
    CHECK(CultureCurrenciesTestUnitsShow(5, 2, "USD", "$0.05"));
    CHECK(CultureCurrenciesTestUnitsShow(0, 0, "USD", "$0.00"));
    CHECK(CultureCurrenciesTestUnitsShow(7, 0, "USD", "$7.00"));
    CHECK(CultureCurrenciesTestUnitsShow(75, 1, "USD", "$7.50"));
    CHECK(CultureCurrenciesTestUnitsShow(-1099, 2, "USD", "-$10.99"));
    CHECK(CultureCurrenciesTestUnitsShow(1099, 2, "JPY",
                                         "\xC2\xA5"
                                         "11"));
    CHECK(CultureCurrenciesTestUnitsShow(1099, 2, "KWD",
                                         "KWD\xC2\xA0"
                                         "10.990"));
    // 반은 짝수 쪽이고, 올림이 앞자리로 넘어간다.
    CHECK(CultureCurrenciesTestUnitsShow(1085, 3, "USD", "$1.08"));
    CHECK(CultureCurrenciesTestUnitsShow(1095, 3, "USD", "$1.10"));
    CHECK(CultureCurrenciesTestUnitsShow(10851, 4, "USD", "$1.09"));
    CHECK(CultureCurrenciesTestUnitsShow(9995, 3, "USD", "$10.00"));
    CHECK(CultureCurrenciesTestUnitsShow(999999, 3, "USD", "$1,000.00"));
    CHECK(CultureCurrenciesTestUnitsShow(50, 2, "JPY",
                                         "\xC2\xA5"
                                         "0"));
    CHECK(CultureCurrenciesTestUnitsShow(150, 2, "JPY",
                                         "\xC2\xA5"
                                         "2"));
    CHECK(CultureCurrenciesTestUnitsShow(1000000000000000, 15, "USD", "$1.00"));
    CHECK(CultureCurrenciesTestUnitsShow(NumericLimits<int64>::Max(), 0, "USD",
                                         "$9,223,372,036,854,775,807.00"));
    CHECK(CultureCurrenciesTestUnitsShow(NumericLimits<int64>::Lowest(), 0, "USD",
                                         "-$9,223,372,036,854,775,808.00"));
    CHECK(CultureCurrenciesTestUnitsShow(NumericLimits<int64>::Lowest(), 15, "USD", "-$9,223.37"));
    CHECK(CultureCurrenciesTestUnitsShow(NumericLimits<int64>::Max(), 15, "KWD",
                                         "KWD\xC2\xA0"
                                         "9,223.372"));
    // 모든 단위 자릿수에서 1과 -1.5다.
    int64 one = 1;
    for (uint8 unitDigits = 0; unitDigits <= MaxTextNumberFractionDigits; ++unitDigits) {
        CHECK(CultureCurrenciesTestUnitsShow(one, unitDigits, "USD", "$1.00"));
        if (unitDigits != 0) {
            CHECK(CultureCurrenciesTestUnitsShow(-one / 2 * 3, unitDigits, "USD", "-$1.50"));
        }

        one *= 10;
    }

    // 실수 금액과 같은 글자다(0이 된 음수의 부호까지).
    SystemAllocator allocator;
    for (const StringView culture : {"en", "de-CH", "nl", "ar-EG", "bn"}) {
        for (const int64 cents :
             {int64{-123456}, int64{-1}, int64{0}, int64{99}, int64{100000000}}) {
            String real(allocator);
            String exact(allocator);
            const CultureRules rules = CultureCurrenciesTestRules(culture);
            rules.FormatCurrency(
                CultureCurrenciesTestAmount(static_cast<double>(cents) / 100.0, "USD"), real);
            rules.FormatCurrency(CultureCurrenciesTestUnits(cents, 2, "USD"), exact);
            CHECK(real.View() == exact.View());
        }
    }

    String real(allocator);
    String exact(allocator);
    CultureCurrenciesTestRules("en").FormatCurrency(CultureCurrenciesTestAmount(-0.001, "USD"),
                                                    real);
    CultureCurrenciesTestRules("en").FormatCurrency(CultureCurrenciesTestUnits(-1, 3, "USD"),
                                                    exact);
    CHECK(real.View() == exact.View());
}

TEST(CultureCurrencies_AmountRejectsBadCodesAndDigits) {
    for (const StringView code : {"", "US", "USDT", "usd", "U5D", "US ", "\xC3\xA9S"}) {
        auto amount = TextCurrency::TryFromAmount(1.0, code);
        CHECK(!amount && amount.Error() == ErrorCode::InvalidArgument);
        auto units = TextCurrency::TryFromMinorUnits(1, 2, code);
        CHECK(!units && units.Error() == ErrorCode::InvalidArgument);
    }

    CHECK(TextCurrency::TryFromMinorUnits(1, MaxTextNumberFractionDigits, "USD"));
    auto tooFine = TextCurrency::TryFromMinorUnits(1, MaxTextNumberFractionDigits + 1, "USD");
    CHECK(!tooFine && tooFine.Error() == ErrorCode::InvalidArgument);

    const TextCurrency none;
    CHECK(none.Code() == StringView("XXX") && !none.IsMinorUnits() && none.Amount() == 0.0);
    const TextCurrency units = CultureCurrenciesTestUnits(1099, 2, "USD");
    CHECK(units.IsMinorUnits() && units.MinorUnits() == 1099 && units.UnitDigits() == 2 &&
          units.Code() == StringView("USD"));
}

// 모든 언어의 표가 읽히는지 본다(색인이 서로 맞지 않으면 여기서 깨진다).
TEST(CultureCurrencies_EveryCultureFormatsCurrencyAndDuration) {
    SystemAllocator allocator;
    for (const detail::cldr::LocaleIndex& locale : detail::cldr::CurrencyLocales) {
        REQUIRE(locale.index < detail::cldr::CurrencyProfilesCount);
        const CultureRules rules = CultureCurrenciesTestRules(StringView(locale.key));
        for (const StringView code : {"USD", "EUR", "JPY", "KWD", "QQQ"}) {
            String positive(allocator);
            String negative(allocator);
            rules.FormatCurrency(CultureCurrenciesTestAmount(1234.5, code), positive);
            rules.FormatCurrency(CultureCurrenciesTestAmount(-1234.5, code), negative);
            CHECK(positive.View().ByteCount() > 4);
            CHECK(negative.View().ByteCount() > positive.View().ByteCount() - 2);
            CHECK(negative.View() != positive.View());
        }

        String span(allocator);
        rules.FormatDuration(CultureCurrenciesTestSeconds(3723), span);
        CHECK(span.View().ByteCount() >= 7);
    }
}

TEST(CultureCurrencies_FormatArgumentsFollowTheContext) {
    const Text took =
        CultureCurrenciesTestTook.Format({{"Time", CultureCurrenciesTestSeconds(3723)}});
    const Text price =
        CultureCurrenciesTestPrice.Format({{"Price", CultureCurrenciesTestUnits(1099, 2, "USD")}});
    const TextContextSnapshot english = TextContextSnapshot::Source();
    const TextContextSnapshot danish = CultureCurrenciesTestContext("da");
    const TextContextSnapshot german = CultureCurrenciesTestContext("de");
    CHECK(CultureCurrenciesTestShows(took, english, "Took 1:02:03"));
    CHECK(CultureCurrenciesTestShows(took, danish, "Took 1.02.03"));
    CHECK(CultureCurrenciesTestShows(price, english, "$10.99 $10.99"));
    CHECK(CultureCurrenciesTestShows(price, german, "10,99\xC2\xA0$ 10,99\xC2\xA0$"));
    CHECK(CultureCurrenciesTestShows(
        CultureCurrenciesTestTime.Format({{"Time", CultureCurrenciesTestSeconds(-5)}}), english,
        "-0:05"));
}

TEST(CultureCurrencies_MismatchedTranslationsUseThePlainForm) {
    // 번역이 종류를 어긋나게 쓰면 그 값의 {Name} 표기이고, plural·select는 other다.
    const CatalogEntry entries[] = {
        {CodeKeyTextId("CultureCurrenciesTest.Time"), CodeTextSourceRevision("{Time}"),
         "{Time, number}|{Time, number, percent}|{Time, plural, other {p}}"},
        {CodeKeyTextId("CultureCurrenciesTest.TimeSelected"), CodeTextSourceRevision("{Time}"),
         "{Time, select, other {s}}"},
        {CodeKeyTextId("CultureCurrenciesTest.Plain"), CodeTextSourceRevision("{Price}"),
         "{Price, date}|{Price, time, short}"},
        {CodeKeyTextId("CultureCurrenciesTest.PriceSelected"), CodeTextSourceRevision("{Price}"),
         "{Price, number}|{Price, plural, other {p}}"},
        {CodeKeyTextId("CultureCurrenciesTest.Any"), CodeTextSourceRevision("{Count} {Name}"),
         "{Count, duration}|{Name, number, currency}"}};
    auto catalog = CatalogSnapshot::Create("de", 1, Span<const CatalogEntry>(entries));
    REQUIRE(catalog);
    const TextContextSnapshot german = test::localization::ContextOf(catalog.Value());
    const TimeSpan span = CultureCurrenciesTestSeconds(90);
    const TextCurrency amount = CultureCurrenciesTestUnits(150, 2, "EUR");
    CHECK(CultureCurrenciesTestShows(CultureCurrenciesTestTime.Format({{"Time", span}}), german,
                                     "1:30|1:30|p"));
    CHECK(CultureCurrenciesTestShows(CultureCurrenciesTestTimeSelected.Format({{"Time", span}}),
                                     german, "s"));
    CHECK(CultureCurrenciesTestShows(CultureCurrenciesTestPlain.Format({{"Price", amount}}), german,
                                     "1,50\xC2\xA0\xE2\x82\xAC|1,50\xC2\xA0\xE2\x82\xAC"));
    CHECK(CultureCurrenciesTestShows(CultureCurrenciesTestPriceSelected.Format({{"Price", amount}}),
                                     german, "1,50\xC2\xA0\xE2\x82\xAC|p"));
    CHECK(CultureCurrenciesTestShows(
        CultureCurrenciesTestAny.Format({{"Count", 1234}, {"Name", Text::FromValue("Bob")}}),
        german, "1.234|Bob"));
}

TEST(CultureCurrencies_JosaReadsTheShownForm) {
    // 기간은 끝 숫자 3(삼 — 을), 금액은 500(오백 — 을)과 0이 아닌 끝 9(구 — 를)다.
    const TextContextSnapshot korean = CultureCurrenciesTestContext("ko");
    const TimeSpan span = CultureCurrenciesTestSeconds(3723);
    CHECK(CultureCurrenciesTestShows(
        CultureCurrenciesTestJosa.Format(
            {{"Time", span}, {"Price", CultureCurrenciesTestUnits(500, 0, "KRW")}}),
        korean,
        "1:02:03\xEC\x9D\x84 \xE2\x82\xA9"
        "500\xEC\x9D\x84"));
    CHECK(CultureCurrenciesTestShows(
        CultureCurrenciesTestJosa.Format({{"Time", CultureCurrenciesTestSeconds(125)},
                                          {"Price", CultureCurrenciesTestUnits(1099, 2, "USD")}}),
        korean, "2:05\xEB\xA5\xBC US$10.99\xEB\xA5\xBC"));
}

} // namespace rocks
