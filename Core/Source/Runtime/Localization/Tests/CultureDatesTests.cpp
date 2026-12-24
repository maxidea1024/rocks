#include "../Private/CldrDates.generated.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Time/DateTime.h>
#include <Localization/CodeTextId.h>
#include <Localization/CultureRules.h>
#include <Localization/CultureTag.h>
#include <Localization/Loc.h>
#include <Localization/TextContext.h>
#include <Localization/TextWallClock.h>
#include <Platform/Fatal.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>
#include "TextContextTestSupport.h"

// 백분율과 날짜·시각 시험이다(Docs/Design/Localization 5.7절 "LZ8 구현 규칙", 10장 백분율·날짜·시각
// 행). 기대 글자는 CLDR 49 원본(numbers.json·ca-gregorian.json)의 패턴과 이름을 손으로 편 것이다.
namespace rocks {

namespace {

constexpr TextLiteral CultureDatesTestPercent =
    Loc("CultureDatesTest.Percent", "{Ratio, number, percent}");
constexpr TextLiteral CultureDatesTestPercentJosa =
    Loc("CultureDatesTest.PercentJosa",
        "{Ratio, number, percent}{Ratio, josa, \xEC\x9D\x84} {Ratio}{Ratio, josa, \xEC\x9D\x84}");
constexpr TextLiteral CultureDatesTestSaved =
    Loc("CultureDatesTest.Saved", "{When, date, medium} {When, time, short}");
constexpr TextLiteral CultureDatesTestPlain = Loc("CultureDatesTest.Plain", "{When}");
constexpr TextLiteral CultureDatesTestDateOnly = Loc("CultureDatesTest.DateOnly", "{When, date}");
constexpr TextLiteral CultureDatesTestTimeOnly = Loc("CultureDatesTest.TimeOnly", "{When, time}");
constexpr TextLiteral CultureDatesTestStyles =
    Loc("CultureDatesTest.Styles", "{When, date, short}|{When, date, long}|{When, date, full}|"
                                   "{When, time, medium}");
constexpr TextLiteral CultureDatesTestSelected = Loc("CultureDatesTest.Selected", "{When}");
constexpr TextLiteral CultureDatesTestAny = Loc("CultureDatesTest.Any", "{Count} {Name}");
constexpr TextLiteral CultureDatesTestName = Loc("CultureDatesTest.Name", "{Name}");
constexpr TextLiteral CultureDatesTestJosa =
    Loc("CultureDatesTest.Josa", "{When, date, full}{When, josa, \xEC\x9C\xBC\xEB\xA1\x9C}");
constexpr TextLiteral CultureDatesTestJosaAlone =
    Loc("CultureDatesTest.JosaAlone", "{When, josa, \xEC\x9D\x84}/{When}");

CultureRules CultureDatesTestRules(StringView culture) noexcept {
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

DateTime CultureDatesTestTime(int32 year, int32 month, int32 day, int32 hour, int32 minute,
                              int32 second) noexcept {
    auto made = DateTime::TryFromDate(year, month, day, hour, minute, second);
    if (!made) {
        platform::Fatal("The test time is not valid");
    }

    return made.Value();
}

bool CultureDatesTestPercentShows(StringView culture, const TextNumber& ratio,
                                  StringView expected) {
    SystemAllocator allocator;
    String out(allocator);
    CultureDatesTestRules(culture).FormatPercent(ratio, out);
    return out.View() == expected;
}

bool CultureDatesTestDateShows(StringView culture, DateTime wall, TextDateStyle style,
                               StringView expected) {
    SystemAllocator allocator;
    String out(allocator);
    CultureDatesTestRules(culture).FormatDate(wall, style, out);
    return out.View() == expected;
}

bool CultureDatesTestTimeShows(StringView culture, DateTime wall, TextTimeStyle style,
                               StringView expected) {
    SystemAllocator allocator;
    String out(allocator);
    CultureDatesTestRules(culture).FormatTime(wall, style, out);
    return out.View() == expected;
}

// culture의 짧은·중간·긴·전체 날짜가 차례로 expected인지다.
bool CultureDatesTestAllDates(StringView culture, DateTime wall, const StringView (&expected)[4]) {
    constexpr TextDateStyle Styles[] = {TextDateStyle::Short, TextDateStyle::Medium,
                                        TextDateStyle::Long, TextDateStyle::Full};
    for (usize index = 0; index < 4; ++index) {
        if (!CultureDatesTestDateShows(culture, wall, Styles[index], expected[index])) {
            return false;
        }
    }

    return true;
}

TextContextSnapshot CultureDatesTestContext(StringView culture) noexcept {
    auto made = TextContextSnapshot::Create(CultureTag::Parse(culture).Value(), {});
    if (!made) {
        platform::Fatal("The test text context could not be created");
    }

    return Move(made.Value());
}

bool CultureDatesTestShows(const Text& text, const TextContextSnapshot& context,
                           StringView expected) {
    auto resolved = ResolveText(text, context);
    CHECK(resolved);
    return resolved && resolved.Value().value.View() == expected;
}

} // namespace

TEST(CultureDates_PercentFollowsTheCulturePattern) {
    const TextNumber quarter = TextNumber::Real(0.25);
    CHECK(CultureDatesTestPercentShows("en", quarter, "25%"));
    CHECK(CultureDatesTestPercentShows("ko", quarter, "25%"));
    CHECK(CultureDatesTestPercentShows("tr", quarter, "%25"));
    CHECK(CultureDatesTestPercentShows("eu", quarter,
                                       "%\xC2\xA0"
                                       "25"));
    CHECK(CultureDatesTestPercentShows("de", quarter, "25\xC2\xA0%"));
    CHECK(CultureDatesTestPercentShows("fr", quarter, "25\xC2\xA0%"));
    // 아랍 숫자와 그 숫자 체계의 백분율 기호(U+066A U+061C)다.
    CHECK(CultureDatesTestPercentShows("ar", quarter, "\xD9\xA2\xD9\xA5\xD9\xAA\xD8\x9C"));

    // 부호는 앞 기호보다 앞이다.
    CHECK(CultureDatesTestPercentShows("en", TextNumber::Real(-0.25), "-25%"));
    CHECK(CultureDatesTestPercentShows("tr", TextNumber::Real(-0.25), "-%25"));

    // 묶음은 백분율 패턴의 크기다(hi 3·2, bn은 숫자와 달리 3·3).
    CHECK(CultureDatesTestPercentShows("en", TextNumber::Signed(12345), "1,234,500%"));
    CHECK(CultureDatesTestPercentShows("hi", TextNumber::Signed(12345), "12,34,500%"));
    CHECK(CultureDatesTestPercentShows(
        "bn", TextNumber::Signed(12345),
        "\xE0\xA7\xA7,\xE0\xA7\xA8\xE0\xA7\xA9\xE0\xA7\xAA,\xE0\xA7\xAB\xE0\xA7\xA6\xE0\xA7\xA6%"));
}

TEST(CultureDates_PercentRoundsAndKeepsLargeIntegers) {
    CHECK(CultureDatesTestPercentShows("en", TextNumber::Signed(1), "100%"));
    CHECK(CultureDatesTestPercentShows("en", TextNumber::Unsigned(2), "200%"));
    CHECK(CultureDatesTestPercentShows("en", TextNumber::Real(0.0), "0%"));
    CHECK(CultureDatesTestPercentShows("en", TextNumber::Real(0.994), "99%"));
    CHECK(CultureDatesTestPercentShows("en", TextNumber::Real(0.996), "100%"));
    // double 곱셈의 끝수다(0.285 × 100 = 28.499999999999996).
    CHECK(CultureDatesTestPercentShows("en", TextNumber::Real(0.285), "28%"));
    // 정수 백분율을 100으로 나눈 비율은 모두 그 정수로 돌아온다(진행 창·오디오 인스펙터).
    for (int64 percent = 0; percent <= 200; ++percent) {
        char storage[8];
        FixedStringBuilder expected{Span<char>(storage)};
        REQUIRE(expected.TryAppendFormat("{}%", percent));
        CHECK(CultureDatesTestPercentShows(
            "en", TextNumber::Real(static_cast<double>(percent) / 100.0), expected.View()));
    }

    // 반올림해 0이 된 음수는 부호가 남는다(숫자와 같다).
    CHECK(CultureDatesTestPercentShows("en", TextNumber::Real(-0.001), "-0%"));
    CHECK(CultureDatesTestPercentShows(
        "en", TextNumber::Real(platform::PlatformMath::QuietNaN<double>()), "NaN%"));
    CHECK(CultureDatesTestPercentShows(
        "en", TextNumber::Real(-platform::PlatformMath::Infinity<double>()), "-\xE2\x88\x9E%"));
    // 100을 곱해 넘치지 않는 가장 큰 정수는 정확하다.
    CHECK(CultureDatesTestPercentShows("en", TextNumber::Signed(92233720368547758),
                                       "9,223,372,036,854,775,800%"));
    CHECK(CultureDatesTestPercentShows("en", TextNumber::Unsigned(184467440737095516),
                                       "18,446,744,073,709,551,600%"));
    // 넘치면 double로 곱한다(INT64_MIN = -2^63).
    CHECK(CultureDatesTestPercentShows("en", TextNumber::Signed(NumericLimits<int64>::Min()),
                                       "-922,337,203,685,477,580,800%"));
    // ratio의 소수 자리 설정은 쓰지 않는다.
    TextNumber fine = TextNumber::Real(0.12345);
    fine.minFractionDigits = 2;
    CHECK(CultureDatesTestPercentShows("en", fine, "12%"));
}

TEST(CultureDates_DateStylesFollowTheCulture) {
    // 2026-12-24는 목요일이다.
    const DateTime day = CultureDatesTestTime(2026, 12, 24, 19, 17, 5);
    CHECK(CultureDatesTestAllDates(
        "en", day,
        {"12/24/26", "Dec 24, 2026", "December 24, 2026", "Thursday, December 24, 2026"}));
    CHECK(CultureDatesTestAllDates(
        "en-GB", day,
        {"24/12/2026", "24 Dec 2026", "24 December 2026", "Thursday, 24 December 2026"}));
    // "26. 12. 24.", "2026. 12. 24.", "2026년 12월 24일", "2026년 12월 24일 목요일"
    CHECK(CultureDatesTestAllDates(
        "ko", day,
        {"26. 12. 24.", "2026. 12. 24.", "2026\xEB\x85\x84 12\xEC\x9B\x94 24\xEC\x9D\xBC",
         "2026\xEB\x85\x84 12\xEC\x9B\x94 24\xEC\x9D\xBC \xEB\xAA\xA9\xEC\x9A\x94\xEC\x9D\xBC"}));
    CHECK(CultureDatesTestAllDates(
        "de", day,
        {"24.12.26", "24.12.2026", "24. Dezember 2026", "Donnerstag, 24. Dezember 2026"}));
    // 인용한 글자('de')는 필드가 아니다.
    CHECK(CultureDatesTestDateShows("es-MX", day, TextDateStyle::Long, "24 de diciembre de 2026"));
    // 인용 안의 키릴 글자와 인용 밖의 마침표다(bg "d.MM.y 'г'.").
    CHECK(CultureDatesTestDateShows("bg", day, TextDateStyle::Medium,
                                    "24.12.2026\xE2\x80\xAF\xD0\xB3."));
    // 요일이 독립형(cccc) 이름이다(fi "torstai" — 문장 안 꼴은 "torstaina").
    CHECK(CultureDatesTestDateShows("fi", day, TextDateStyle::Full, "torstai 24. joulukuuta 2026"));
    // 짧은 요일(EEE)을 쓰는 언어다(ak).
    CHECK(CultureDatesTestDateShows("ak", day, TextDateStyle::Full,
                                    "Yaw, 24, \xC6\x86p\xC9\x9Bnimma, 2026"));
    // "2026/12/24", "2026年12月24日木曜日"
    CHECK(CultureDatesTestDateShows("ja", day, TextDateStyle::Medium, "2026/12/24"));
    CHECK(CultureDatesTestDateShows("ja", day, TextDateStyle::Full,
                                    "2026\xE5\xB9\xB4"
                                    "12\xE6\x9C\x88"
                                    "24\xE6\x97\xA5\xE6\x9C\xA8\xE6\x9B\x9C\xE6\x97\xA5"));
    // 아랍 숫자와 방향 표지(U+200F)다.
    CHECK(CultureDatesTestDateShows("ar", day, TextDateStyle::Short,
                                    "\xD9\xA2\xD9\xA4\xE2\x80\x8F/\xD9\xA1\xD9\xA2\xE2\x80\x8F/"
                                    "\xD9\xA2\xD9\xA0\xD9\xA2\xD9\xA6"));
    // 그레고리력이고 기원 이름이 붙는다(th "24 ธันวาคม ค.ศ. 2026").
    CHECK(CultureDatesTestDateShows(
        "th", day, TextDateStyle::Long,
        "24 \xE0\xB8\x98\xE0\xB8\xB1\xE0\xB8\x99\xE0\xB8\xA7\xE0\xB8\xB2\xE0\xB8\x84\xE0\xB8\xA1 "
        "\xE0\xB8\x84.\xE0\xB8\xA8. 2026"));

    // 달 약어에 마침표가 있는 언어다(hu "y. MMM d."), 끝 요일 "csütörtök".
    CHECK(CultureDatesTestAllDates("hu", day,
                                   {"2026. 12. 24.", "2026. dec. 24.", "2026. december 24.",
                                    "2026. december 24., cs\xC3\xBCt\xC3\xB6rt\xC3\xB6k"}));

    // 표에 없는 언어는 root 표기다.
    SystemAllocator allocator;
    String root(allocator);
    CultureRules::Root().FormatDate(day, TextDateStyle::Short, root);
    REQUIRE(root.TryAppend(" "));
    CultureRules::Root().FormatTime(day, TextTimeStyle::Medium, root);
    CHECK(root.View() == "2026-12-24 19:17:05");
}

TEST(CultureDates_YearsAndPadding) {
    const DateTime first = DateTime::MinValue();
    CHECK(CultureDatesTestDateShows("en", first, TextDateStyle::Medium, "Jan 1, 1"));
    CHECK(CultureDatesTestDateShows("en", first, TextDateStyle::Short, "1/1/01"));
    CHECK(CultureDatesTestDateShows("en", first, TextDateStyle::Full, "Monday, January 1, 1"));
    CHECK(CultureDatesTestDateShows("en", DateTime::MaxValue(), TextDateStyle::Full,
                                    "Friday, December 31, 9999"));
    CHECK(CultureDatesTestDateShows("en", CultureDatesTestTime(2000, 2, 29, 0, 0, 0),
                                    TextDateStyle::Short, "2/29/00"));
    CHECK(CultureDatesTestDateShows("de", CultureDatesTestTime(2005, 3, 4, 0, 0, 0),
                                    TextDateStyle::Short, "04.03.05"));
}

TEST(CultureDates_TimeStylesFollowTheCulture) {
    const DateTime evening = CultureDatesTestTime(2026, 12, 24, 19, 7, 5);
    const DateTime midnight = CultureDatesTestTime(2026, 12, 24, 0, 0, 0);
    const DateTime noon = CultureDatesTestTime(2026, 12, 24, 12, 0, 0);
    // en의 시각과 AM·PM 사이는 좁은 비분리 공백(U+202F)이다.
    CHECK(CultureDatesTestTimeShows("en", evening, TextTimeStyle::Short, "7:07\xE2\x80\xAFPM"));
    CHECK(CultureDatesTestTimeShows("en", evening, TextTimeStyle::Medium, "7:07:05\xE2\x80\xAFPM"));
    CHECK(CultureDatesTestTimeShows("en", midnight, TextTimeStyle::Short,
                                    "12:00\xE2\x80\xAF"
                                    "AM"));
    CHECK(CultureDatesTestTimeShows("en", noon, TextTimeStyle::Short, "12:00\xE2\x80\xAFPM"));
    CHECK(CultureDatesTestTimeShows("en", CultureDatesTestTime(2026, 1, 1, 13, 5, 0),
                                    TextTimeStyle::Short, "1:05\xE2\x80\xAFPM"));
    CHECK(CultureDatesTestTimeShows("en", CultureDatesTestTime(2026, 1, 1, 11, 59, 59),
                                    TextTimeStyle::Medium,
                                    "11:59:59\xE2\x80\xAF"
                                    "AM"));
    CHECK(CultureDatesTestTimeShows("en-GB", evening, TextTimeStyle::Short, "19:07"));
    // "오후 7:07"
    CHECK(CultureDatesTestTimeShows("ko", evening, TextTimeStyle::Short,
                                    "\xEC\x98\xA4\xED\x9B\x84 7:07"));
    CHECK(CultureDatesTestTimeShows("fi", evening, TextTimeStyle::Medium, "19.07.05"));
    // 인용 밖의 글자가 붙는다(th "HH:mm น.").
    CHECK(CultureDatesTestTimeShows("th", evening, TextTimeStyle::Short, "19:07 \xE0\xB8\x99."));
    CHECK(CultureDatesTestTimeShows("ja", CultureDatesTestTime(2026, 1, 1, 7, 7, 0),
                                    TextTimeStyle::Short, "7:07"));
    // 분·초를 채우지 않는 언어다.
    CHECK(CultureDatesTestTimeShows("yo", evening, TextTimeStyle::Medium, "19:7:5"));
}

TEST(CultureDates_DayPeriodsNameEveryHour) {
    // zh-Hant "Bh:mm": 凌晨 0–4, 清晨 5–7, 上午 8–11, 中午 12, 下午 13–18, 晚上 19–23.
    constexpr StringView Night = "\xE5\x87\x8C\xE6\x99\xA8";
    constexpr StringView Dawn = "\xE6\xB8\x85\xE6\x99\xA8";
    constexpr StringView Morning = "\xE4\xB8\x8A\xE5\x8D\x88";
    constexpr StringView Noon = "\xE4\xB8\xAD\xE5\x8D\x88";
    constexpr StringView Afternoon = "\xE4\xB8\x8B\xE5\x8D\x88";
    constexpr StringView Evening = "\xE6\x99\x9A\xE4\xB8\x8A";
    SystemAllocator allocator;
    for (int32 hour = 0; hour < 24; ++hour) {
        StringView period = Evening;
        if (hour < 5) {
            period = Night;
        } else if (hour < 8) {
            period = Dawn;
        } else if (hour < 12) {
            period = Morning;
        } else if (hour < 13) {
            period = Noon;
        } else if (hour < 19) {
            period = Afternoon;
        }

        StringBuilder<> expected(allocator);
        REQUIRE(expected.TryAppendFormat("{}{}:30", period, hour % 12 == 0 ? 12 : hour % 12));
        CHECK(CultureDatesTestTimeShows("zh-Hant", CultureDatesTestTime(2026, 1, 1, hour, 30, 0),
                                        TextTimeStyle::Short, expected.View()));
    }
}

TEST(CultureDates_EveryProfileFormatsEveryStyle) {
    // 표의 모든 키가 모든 스타일을 낸다(쓰지 않는다고 비워 둔 이름을 패턴이 찾으면 Fatal이다).
    SystemAllocator allocator;
    String out(allocator);
    for (const detail::cldr::LocaleIndex& entry : detail::cldr::DateLocales) {
        REQUIRE(entry.index < detail::cldr::DateProfilesCount);
        const CultureRules rules = CultureDatesTestRules(StringView(entry.key));
        for (int32 month = 1; month <= 12; ++month) {
            const DateTime wall = CultureDatesTestTime(2026, month, month * 2, month * 2 - 1, 5, 9);
            for (const TextDateStyle style : {TextDateStyle::Short, TextDateStyle::Medium,
                                              TextDateStyle::Long, TextDateStyle::Full}) {
                out.Clear();
                rules.FormatDate(wall, style, out);
                CHECK(!out.View().IsEmpty());
            }

            for (const TextTimeStyle style : {TextTimeStyle::Short, TextTimeStyle::Medium}) {
                out.Clear();
                rules.FormatTime(wall, style, out);
                CHECK(!out.View().IsEmpty());
            }
        }
    }
}

TEST(CultureDates_FormatArgumentsFollowTheContext) {
    const TextContextSnapshot english = TextContextSnapshot::Source();
    const TextContextSnapshot korean = CultureDatesTestContext("ko");
    const TextContextSnapshot german = CultureDatesTestContext("de");
    const TextWallClock wall{CultureDatesTestTime(2026, 12, 24, 19, 17, 5)};

    const Text saved = CultureDatesTestSaved.Format({{"When", wall}});
    CHECK(CultureDatesTestShows(saved, english, "Dec 24, 2026 7:17\xE2\x80\xAFPM"));
    CHECK(CultureDatesTestShows(saved, korean, "2026. 12. 24. \xEC\x98\xA4\xED\x9B\x84 7:17"));
    CHECK(CultureDatesTestShows(saved, german, "24.12.2026 19:17"));

    // 스타일이 없으면 medium이고, 형식이 없으면 짧은 날짜와 시각이다.
    CHECK(CultureDatesTestShows(CultureDatesTestDateOnly.Format({{"When", wall}}), english,
                                "Dec 24, 2026"));
    CHECK(CultureDatesTestShows(CultureDatesTestTimeOnly.Format({{"When", wall}}), english,
                                "7:17:05\xE2\x80\xAFPM"));
    CHECK(CultureDatesTestShows(CultureDatesTestPlain.Format({{"When", wall}}), english,
                                "12/24/26 7:17\xE2\x80\xAFPM"));
    CHECK(CultureDatesTestShows(CultureDatesTestStyles.Format({{"When", wall}}), german,
                                "24.12.26|24. Dezember 2026|Donnerstag, 24. Dezember 2026|"
                                "19:17:05"));

    const Text percent = CultureDatesTestPercent.Format({{"Ratio", 0.25}});
    CHECK(CultureDatesTestShows(percent, english, "25%"));
    CHECK(CultureDatesTestShows(percent, german, "25\xC2\xA0%"));
    CHECK(CultureDatesTestShows(CultureDatesTestPercent.Format({{"Ratio", 1}}), english, "100%"));
}

TEST(CultureDates_UtcArgumentsShowLocalTime) {
    // UTC 인자는 OS 지역 시각으로 바꾼 벽시계와 같다(시간대가 어디든).
    const DateTime utc = CultureDatesTestTime(2026, 7, 1, 23, 30, 0);
    auto local = utc.TryToLocal();
    REQUIRE(local);
    const TextContextSnapshot english = TextContextSnapshot::Source();
    auto expected = ResolveText(
        CultureDatesTestSaved.Format({{"When", TextWallClock{local.Value()}}}), english);
    REQUIRE(expected);
    CHECK(CultureDatesTestShows(CultureDatesTestSaved.Format({{"When", utc}}), english,
                                expected.Value().value.View()));
}

TEST(CultureDates_FailedLocalConversionSaysUtc) {
    // 범위 끝의 UTC는 시간대에 따라 지역 시각으로 바꾸지 못한다. 그때는 UTC 표기이고 시각 뒤에만 "
    // UTC"가 붙는다. 바꿀 수 있으면 벽시계 표기와 같다.
    const TextContextSnapshot english = TextContextSnapshot::Source();
    SystemAllocator allocator;
    for (const DateTime utc : {DateTime::MinValue(), DateTime::MaxValue()}) {
        auto local = utc.TryToLocal();
        const TextWallClock shown{local ? local.Value() : utc};
        const StringView suffix = local ? StringView() : StringView(" UTC");
        for (const TextLiteral& form :
             {CultureDatesTestSaved, CultureDatesTestTimeOnly, CultureDatesTestPlain}) {
            auto expected = ResolveText(form.Format({{"When", shown}}), english);
            REQUIRE(expected);
            String text(allocator);
            REQUIRE(text.TryAssign(expected.Value().value.View()));
            REQUIRE(text.TryAppend(suffix));
            CHECK(CultureDatesTestShows(form.Format({{"When", utc}}), english, text.View()));
        }

        auto dateOnly = ResolveText(CultureDatesTestDateOnly.Format({{"When", shown}}), english);
        REQUIRE(dateOnly);
        CHECK(CultureDatesTestShows(CultureDatesTestDateOnly.Format({{"When", utc}}), english,
                                    dateOnly.Value().value.View()));
    }
}

TEST(CultureDates_MismatchedTranslationsUseThePlainForm) {
    // 번역이 종류를 어긋나게 쓰면 그 값의 {Name} 표기이고, plural·select는 other다. 한 문구에서 한
    // 인자를 두 종류로 쓰면 서식 오류라 종류마다 문구를 나눈다.
    const CatalogEntry entries[] = {
        {CodeKeyTextId("CultureDatesTest.Plain"), CodeTextSourceRevision("{When}"),
         "{When, number}|{When, number, percent}|{When, plural, other {p}}"},
        {CodeKeyTextId("CultureDatesTest.Selected"), CodeTextSourceRevision("{When}"),
         "{When, select, other {s}}"},
        {CodeKeyTextId("CultureDatesTest.Any"), CodeTextSourceRevision("{Count} {Name}"),
         "{Count, date}|{Count, time, short}|{Name, date, full}"},
        {CodeKeyTextId("CultureDatesTest.Name"), CodeTextSourceRevision("{Name}"),
         "{Name, number, percent}"}};
    auto catalog = CatalogSnapshot::Create("de", 1, Span<const CatalogEntry>(entries));
    REQUIRE(catalog);
    const TextContextSnapshot german = test::localization::ContextOf(catalog.Value());
    const TextWallClock wall{CultureDatesTestTime(2026, 12, 24, 19, 17, 5)};
    CHECK(CultureDatesTestShows(CultureDatesTestPlain.Format({{"When", wall}}), german,
                                "24.12.26 19:17|24.12.26 19:17|p"));
    CHECK(CultureDatesTestShows(CultureDatesTestSelected.Format({{"When", wall}}), german, "s"));
    const Text name = Text::FromValue("Bob");
    CHECK(CultureDatesTestShows(CultureDatesTestAny.Format({{"Count", 1234}, {"Name", name}}),
                                german, "1.234|1.234|Bob"));
    CHECK(CultureDatesTestShows(CultureDatesTestName.Format({{"Name", name}}), german, "Bob"));
}

TEST(CultureDates_JosaReadsTheShownForm) {
    const TextContextSnapshot korean = CultureDatesTestContext("ko");
    // 백분율 뒤는 "퍼센트"라 를, 같은 인자를 숫자로 다시 쓰면(0.25 — 오) 숫자 소리다. 0.21은 끝이
    // 1(일)이라 을이다.
    CHECK(CultureDatesTestShows(CultureDatesTestPercentJosa.Format({{"Ratio", 0.21}}), korean,
                                "21%\xEB\xA5\xBC 0.21\xEC\x9D\x84"));
    // "목요일"은 ㄹ 받침이라 로다.
    const TextWallClock wall{CultureDatesTestTime(2026, 12, 24, 19, 17, 5)};
    CHECK(CultureDatesTestShows(
        CultureDatesTestJosa.Format({{"When", wall}}), korean,
        "2026\xEB\x85\x84 12\xEC\x9B\x94 24\xEC\x9D\xBC \xEB\xAA\xA9\xEC\x9A\x94\xEC\x9D\xBC"
        "\xEB\xA1\x9C"));
    // 아직 넣지 않은 시각은 {When} 표기("… 7:17" — 칠)로 본다.
    CHECK(CultureDatesTestShows(CultureDatesTestJosaAlone.Format({{"When", wall}}), korean,
                                "\xEC\x9D\x84/26. 12. 24. \xEC\x98\xA4\xED\x9B\x84 7:17"));
}

} // namespace rocks
