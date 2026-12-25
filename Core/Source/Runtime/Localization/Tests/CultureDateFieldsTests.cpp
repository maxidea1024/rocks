#include "../Private/CldrDates.generated.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Time/DateTime.h>
#include <Core/Time/TimeSpan.h>
#include <Localization/CultureRules.h>
#include <Localization/CultureTag.h>
#include <Localization/Loc.h>
#include <Localization/TextContext.h>
#include <Localization/TextDateTimeSkeleton.h>
#include <Localization/TextWallClock.h>
#include <Platform/Fatal.h>
#include <TestSupport/Test.h>

// 시간대 표시와 날짜·시각 skeleton 시험이다(Docs/Design/Localization 5.9절, 10장 시간대·skeleton
// 행). 기대 글자는 CLDR 49 원본(ca-gregorian.json·timeZoneNames.json)의 패턴과 이름을 편 것이다.
namespace rocks {

namespace {

constexpr TextLiteral CultureFieldsTestZones =
    Loc("CultureFieldsTest.Zones", "{When, time, long}|{When, time, full}");
constexpr TextLiteral CultureFieldsTestMedium =
    Loc("CultureFieldsTest.Medium", "{When, time, medium}|{When, time, medium}");
constexpr TextLiteral CultureFieldsTestPicked =
    Loc("CultureFieldsTest.Picked", "{When, date, ::MMMEd} {When, time, ::Hm}");

CultureRules CultureFieldsTestRules(StringView culture) noexcept {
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

DateTime CultureFieldsTestTime(int32 month, int32 day, int32 hour) noexcept {
    auto made = DateTime::TryFromDate(2026, month, day, hour, 17, 5);
    if (!made) {
        platform::Fatal("The test time is not valid");
    }

    return made.Value();
}

// 2026-12-24(목) 19:17:05가 UTC와 offsetMinutes분 차이인 곳에서 expected로 보이는지다.
bool CultureFieldsTestZoneShows(StringView culture, int64 offsetMinutes, TextTimeStyle style,
                                StringView expected) {
    SystemAllocator allocator;
    String out(allocator);
    CultureFieldsTestRules(culture).FormatTime(
        CultureFieldsTestTime(12, 24, 19),
        TimeSpan::FromTicks(offsetMinutes * TimeSpan::TicksPerMinute), style, out);
    return out.View() == expected;
}

// 2026-12-24(목) hour:17:05가 expected로 보이는지다.
bool CultureFieldsTestHourShows(StringView culture, int32 hour, TextDateTimeSkeleton skeleton,
                                StringView expected) {
    SystemAllocator allocator;
    String out(allocator);
    CultureFieldsTestRules(culture).FormatSkeleton(CultureFieldsTestTime(12, 24, hour), skeleton,
                                                   out);
    return out.View() == expected;
}

bool CultureFieldsTestShows(StringView culture, TextDateTimeSkeleton skeleton,
                            StringView expected) {
    return CultureFieldsTestHourShows(culture, 19, skeleton, expected);
}

bool CultureFieldsTestTextShows(const Text& text, StringView expected) {
    auto resolved = ResolveText(text, TextContextSnapshot::Source());
    CHECK(resolved);
    return resolved && resolved.Value().value.View() == expected;
}

} // namespace

TEST(CultureTimeZones_FollowTheCulture) {
    CHECK(
        CultureFieldsTestZoneShows("en", 540, TextTimeStyle::Long, "7:17:05\xE2\x80\xAFPM GMT+9"));
    CHECK(CultureFieldsTestZoneShows("en", 540, TextTimeStyle::Full,
                                     "7:17:05\xE2\x80\xAFPM GMT+09:00"));
    CHECK(CultureFieldsTestZoneShows("en", 330, TextTimeStyle::Long,
                                     "7:17:05\xE2\x80\xAFPM GMT+5:30"));
    CHECK(CultureFieldsTestZoneShows("en", 330, TextTimeStyle::Full,
                                     "7:17:05\xE2\x80\xAFPM GMT+05:30"));
    CHECK(CultureFieldsTestZoneShows("en", -210, TextTimeStyle::Long,
                                     "7:17:05\xE2\x80\xAFPM GMT-3:30"));
    CHECK(CultureFieldsTestZoneShows("en", -210, TextTimeStyle::Full,
                                     "7:17:05\xE2\x80\xAFPM GMT-03:30"));
    CHECK(
        CultureFieldsTestZoneShows("en", 840, TextTimeStyle::Long, "7:17:05\xE2\x80\xAFPM GMT+14"));
    CHECK(CultureFieldsTestZoneShows("en", -720, TextTimeStyle::Full,
                                     "7:17:05\xE2\x80\xAFPM GMT-12:00"));
    CHECK(CultureFieldsTestZoneShows("en", 0, TextTimeStyle::Long, "7:17:05\xE2\x80\xAFPM GMT"));
    CHECK(CultureFieldsTestZoneShows("en", 0, TextTimeStyle::Full, "7:17:05\xE2\x80\xAFPM GMT"));
    CHECK(CultureFieldsTestZoneShows(
        "ko", 540, TextTimeStyle::Long,
        "\xEC\x98\xA4\xED\x9B\x84 7\xEC\x8B\x9C 17\xEB\xB6\x84 5\xEC\xB4\x88 GMT+9"));
    CHECK(CultureFieldsTestZoneShows(
        "ko", 540, TextTimeStyle::Full,
        "\xEC\x98\xA4\xED\x9B\x84 7\xEC\x8B\x9C 17\xEB\xB6\x84 5\xEC\xB4\x88 GMT+09:00"));
    CHECK(CultureFieldsTestZoneShows("de", 540, TextTimeStyle::Long, "19:17:05 GMT+9"));
    CHECK(CultureFieldsTestZoneShows("de", 540, TextTimeStyle::Full, "19:17:05 GMT+09:00"));
    CHECK(CultureFieldsTestZoneShows("fr", 540, TextTimeStyle::Long, "19:17:05 UTC+9"));
    CHECK(CultureFieldsTestZoneShows("fr", 540, TextTimeStyle::Full, "19:17:05 UTC+09:00"));
    CHECK(CultureFieldsTestZoneShows("ar-EG", 540, TextTimeStyle::Long,
                                     "\xD9\xA7:\xD9\xA1\xD9\xA7:\xD9\xA0\xD9\xA5 \xD9\x85 "
                                     "\xD8\xBA\xD8\xB1\xD9\x8A\xD9\x86\xD8\xAA\xD8\xB4+\xD9\xA9"));
    CHECK(CultureFieldsTestZoneShows(
        "ar-EG", 540, TextTimeStyle::Full,
        "\xD9\xA7:\xD9\xA1\xD9\xA7:\xD9\xA0\xD9\xA5 \xD9\x85 "
        "\xD8\xBA\xD8\xB1\xD9\x8A\xD9\x86\xD8\xAA\xD8\xB4+\xD9\xA0\xD9\xA9:\xD9\xA0\xD9\xA0"));
    CHECK(CultureFieldsTestZoneShows("he", 540, TextTimeStyle::Long,
                                     "19:17:05 GMT\xE2\x80\x8E+9\xE2\x80\x8E"));
    CHECK(CultureFieldsTestZoneShows("he", 540, TextTimeStyle::Full,
                                     "19:17:05 GMT\xE2\x80\x8E+09:00\xE2\x80\x8E"));
    CHECK(CultureFieldsTestZoneShows("cs", 540, TextTimeStyle::Long, "19:17:05 GMT+9"));
    CHECK(CultureFieldsTestZoneShows("cs", 540, TextTimeStyle::Full, "19:17:05, GMT+09:00"));
    CHECK(CultureFieldsTestZoneShows("fi", 540, TextTimeStyle::Long, "19.17.05 UTC+9"));
    CHECK(CultureFieldsTestZoneShows("fi", 540, TextTimeStyle::Full, "19.17.05 UTC+09.00"));
    CHECK(CultureFieldsTestZoneShows("zh", 540, TextTimeStyle::Long, "GMT+9 19:17:05"));
    CHECK(CultureFieldsTestZoneShows("zh", 540, TextTimeStyle::Full, "GMT+09:00 19:17:05"));
    CHECK(CultureFieldsTestZoneShows("fr", -210, TextTimeStyle::Long,
                                     "19:17:05 UTC\xE2\x88\x92"
                                     "3:30"));
    CHECK(CultureFieldsTestZoneShows("he", -210, TextTimeStyle::Long,
                                     "19:17:05 GMT-3:30\xE2\x80\x8E\xE2\x80\x8E"));
    CHECK(
        CultureFieldsTestZoneShows("he", -240, TextTimeStyle::Long, "19:17:05 GMT-4\xE2\x80\x8E"));
    CHECK(CultureFieldsTestZoneShows("fi", -240, TextTimeStyle::Full, "19.17.05 UTC-04.00"));
    CHECK(CultureFieldsTestZoneShows("fr", 0, TextTimeStyle::Full, "19:17:05 UTC"));
}

TEST(CultureTimeZones_DropPartsOfAMinute) {
    // 옛 지방시처럼 초가 든 차이다. 1분보다 작으면 차이가 없는 것과 같다.
    SystemAllocator allocator;
    const CultureRules english = CultureFieldsTestRules("en");
    const DateTime wall = CultureFieldsTestTime(12, 24, 19);
    String out(allocator);
    english.FormatTime(wall, TimeSpan::FromTicks(30472 * TimeSpan::TicksPerSecond),
                       TextTimeStyle::Full, out);
    CHECK(out.View().EndsWith("GMT+08:27"));
    out.Clear();
    english.FormatTime(wall, TimeSpan::FromTicks(-59 * TimeSpan::TicksPerSecond),
                       TextTimeStyle::Full, out);
    CHECK(out.View().EndsWith(" GMT"));
}

TEST(CultureTimeZones_UnknownZoneUsesMedium) {
    SystemAllocator allocator;
    const CultureRules english = CultureFieldsTestRules("en");
    const DateTime wall = CultureFieldsTestTime(12, 24, 19);
    String medium(allocator);
    english.FormatTime(wall, TextTimeStyle::Medium, medium);
    for (const TextTimeStyle style : {TextTimeStyle::Long, TextTimeStyle::Full}) {
        String out(allocator);
        english.FormatTime(wall, style, out);
        CHECK(out.View() == medium.View());
    }

    auto expected = ResolveText(CultureFieldsTestMedium.Format({{"When", TextWallClock{wall}}}),
                                TextContextSnapshot::Source());
    REQUIRE(expected);
    CHECK(CultureFieldsTestTextShows(CultureFieldsTestZones.Format({{"When", TextWallClock{wall}}}),
                                     expected.Value().value.View()));
}

TEST(CultureTimeZones_UtcArgumentsShowTheLocalOffset) {
    // 여름과 겨울의 차이는 그 시각의 것이다. 범위 끝에서 지역 시각으로 바꾸지 못하면 UTC와
    // "GMT"이고 뒤에 " UTC"를 더하지 않는다.
    SystemAllocator allocator;
    for (const DateTime utc : {CultureFieldsTestTime(1, 15, 3), CultureFieldsTestTime(7, 15, 3),
                               DateTime::MinValue(), DateTime::MaxValue()}) {
        auto local = utc.TryToLocal();
        const DateTime wall = local ? local.Value() : utc;
        const TimeSpan offset = TimeSpan::FromTicks(wall.Ticks() - utc.Ticks());
        const CultureRules rules = CultureFieldsTestRules("en");
        String expected(allocator);
        rules.FormatTime(wall, offset, TextTimeStyle::Long, expected);
        REQUIRE(expected.TryAppend("|"));
        rules.FormatTime(wall, offset, TextTimeStyle::Full, expected);
        CHECK(expected.View().Contains("GMT"));
        CHECK(CultureFieldsTestTextShows(CultureFieldsTestZones.Format({{"When", utc}}),
                                         expected.View()));
    }
}

TEST(CultureSkeletons_FollowTheCulture) {
    CHECK(CultureFieldsTestShows("en", TextDateTimeSkeleton::Year, "2026"));
    CHECK(CultureFieldsTestShows("en", TextDateTimeSkeleton::YearMonth, "12/2026"));
    CHECK(CultureFieldsTestShows("en", TextDateTimeSkeleton::YearMonthDay, "12/24/2026"));
    CHECK(
        CultureFieldsTestShows("en", TextDateTimeSkeleton::YearMonthDayWeekday, "Thu, 12/24/2026"));
    CHECK(CultureFieldsTestShows("en", TextDateTimeSkeleton::YearShortMonth, "Dec 2026"));
    CHECK(CultureFieldsTestShows("en", TextDateTimeSkeleton::YearShortMonthDay, "Dec 24, 2026"));
    CHECK(CultureFieldsTestShows("en", TextDateTimeSkeleton::YearShortMonthDayWeekday,
                                 "Thu, Dec 24, 2026"));
    CHECK(CultureFieldsTestShows("en", TextDateTimeSkeleton::YearLongMonth, "December 2026"));
    CHECK(
        CultureFieldsTestShows("en", TextDateTimeSkeleton::YearLongMonthDay, "December 24, 2026"));
    CHECK(CultureFieldsTestShows("en", TextDateTimeSkeleton::YearLongMonthDayWeekday,
                                 "Thu, December 24, 2026"));
    CHECK(CultureFieldsTestShows("en", TextDateTimeSkeleton::MonthDay, "12/24"));
    CHECK(CultureFieldsTestShows("en", TextDateTimeSkeleton::MonthDayWeekday, "Thu, 12/24"));
    CHECK(CultureFieldsTestShows("en", TextDateTimeSkeleton::ShortMonth, "Dec"));
    CHECK(CultureFieldsTestShows("en", TextDateTimeSkeleton::ShortMonthDay, "Dec 24"));
    CHECK(CultureFieldsTestShows("en", TextDateTimeSkeleton::ShortMonthDayWeekday, "Thu, Dec 24"));
    CHECK(CultureFieldsTestShows("en", TextDateTimeSkeleton::LongMonth, "December"));
    CHECK(CultureFieldsTestShows("en", TextDateTimeSkeleton::LongMonthDay, "December 24"));
    CHECK(CultureFieldsTestShows("en", TextDateTimeSkeleton::LongMonthDayWeekday,
                                 "Thu, December 24"));
    CHECK(CultureFieldsTestShows("en", TextDateTimeSkeleton::DayWeekday, "24 Thu"));
    CHECK(CultureFieldsTestShows("en", TextDateTimeSkeleton::ShortWeekday, "Thu"));
    CHECK(CultureFieldsTestShows("en", TextDateTimeSkeleton::LongWeekday, "Thursday"));
    CHECK(CultureFieldsTestShows("en", TextDateTimeSkeleton::Hour12, "7\xE2\x80\xAFPM"));
    CHECK(CultureFieldsTestShows("en", TextDateTimeSkeleton::Hour12Minute, "7:17\xE2\x80\xAFPM"));
    CHECK(CultureFieldsTestShows("en", TextDateTimeSkeleton::Hour12MinuteSecond,
                                 "7:17:05\xE2\x80\xAFPM"));
    CHECK(CultureFieldsTestShows("en", TextDateTimeSkeleton::Hour24, "19"));
    CHECK(CultureFieldsTestShows("en", TextDateTimeSkeleton::Hour24Minute, "19:17"));
    CHECK(CultureFieldsTestShows("en", TextDateTimeSkeleton::Hour24MinuteSecond, "19:17:05"));
    CHECK(CultureFieldsTestShows("en", TextDateTimeSkeleton::MinuteSecond, "17:05"));
    // 달과 요일이 홀로 쓰일 때의 꼴, 이름이 없는 숫자 달, K(0–11시), 인용 글자다.
    CHECK(CultureFieldsTestShows("ko", TextDateTimeSkeleton::YearShortMonthDayWeekday,
                                 "2026\xEB\x85\x84 12\xEC\x9B\x94 24\xEC\x9D\xBC (\xEB\xAA\xA9)"));
    CHECK(CultureFieldsTestShows("ko", TextDateTimeSkeleton::ShortMonthDay,
                                 "12\xEC\x9B\x94 24\xEC\x9D\xBC"));
    CHECK(CultureFieldsTestShows("ko", TextDateTimeSkeleton::LongWeekday,
                                 "\xEB\xAA\xA9\xEC\x9A\x94\xEC\x9D\xBC"));
    CHECK(CultureFieldsTestShows("ko", TextDateTimeSkeleton::Hour12Minute,
                                 "\xEC\x98\xA4\xED\x9B\x84 7:17"));
    CHECK(CultureFieldsTestShows("de", TextDateTimeSkeleton::LongMonthDay, "24. Dezember"));
    CHECK(CultureFieldsTestShows("de", TextDateTimeSkeleton::Hour24, "19 Uhr"));
    CHECK(CultureFieldsTestShows("ja", TextDateTimeSkeleton::LongMonth, "12\xE6\x9C\x88"));
    CHECK(CultureFieldsTestShows("ja", TextDateTimeSkeleton::Hour12Minute,
                                 "\xE5\x8D\x88\xE5\xBE\x8C"
                                 "7:17"));
    CHECK(CultureFieldsTestShows("ja", TextDateTimeSkeleton::ShortMonthDayWeekday,
                                 "12\xE6\x9C\x88"
                                 "24\xE6\x97\xA5(\xE6\x9C\xA8)"));
    CHECK(CultureFieldsTestShows(
        "ru", TextDateTimeSkeleton::YearLongMonth,
        "\xD0\xB4\xD0\xB5\xD0\xBA\xD0\xB0\xD0\xB1\xD1\x80\xD1\x8C 2026\xE2\x80\xAF\xD0\xB3."));
    CHECK(CultureFieldsTestShows("ru", TextDateTimeSkeleton::LongMonthDay,
                                 "24 \xD0\xB4\xD0\xB5\xD0\xBA\xD0\xB0\xD0\xB1\xD1\x80\xD1\x8F"));
    CHECK(CultureFieldsTestShows("ru", TextDateTimeSkeleton::LongMonth,
                                 "\xD0\xB4\xD0\xB5\xD0\xBA\xD0\xB0\xD0\xB1\xD1\x80\xD1\x8C"));
    // 가장 짧은 요일(cccccc)이다.
    CHECK(CultureFieldsTestShows("no", TextDateTimeSkeleton::ShortWeekday, "to."));
    CHECK(CultureFieldsTestShows("mn", TextDateTimeSkeleton::YearMonth, "2026 XII"));
    CHECK(CultureFieldsTestShows("mn", TextDateTimeSkeleton::MonthDay, "XII/24"));
    // 만든 패턴과 고친 원본이다(5.9절).
    CHECK(CultureFieldsTestShows("az-Cyrl", TextDateTimeSkeleton::YearLongMonthDay,
                                 "24 \xD0\xB4\xD0\xB5\xD0\xBA\xD0\xB0\xD0\xB1\xD1\x80 2026"));
    CHECK(CultureFieldsTestShows("gd", TextDateTimeSkeleton::YearShortMonth,
                                 "D\xC3\xB9"
                                 "bh 2026"));
    CHECK(CultureFieldsTestShows("es-AR", TextDateTimeSkeleton::Hour12MinuteSecond,
                                 "7:17:05\xE2\x80\xAFp.\xE2\x80\xAFm."));
    CHECK(CultureFieldsTestShows("fr-CM", TextDateTimeSkeleton::Hour12Minute,
                                 "7:17\xE2\x80\xAFsoir"));
}

// 정오와 자정에서 K(0–11시)는 0, h(1–12시)는 12다.
TEST(CultureSkeletons_NoonAndMidnightFollowTheHourField) {
    CHECK(CultureFieldsTestHourShows("ja", 12, TextDateTimeSkeleton::Hour12Minute,
                                     "\xE5\x8D\x88\xE5\xBE\x8C"
                                     "0:17"));
    CHECK(CultureFieldsTestHourShows("ja", 0, TextDateTimeSkeleton::Hour12Minute,
                                     "\xE5\x8D\x88\xE5\x89\x8D"
                                     "0:17"));
    CHECK(CultureFieldsTestHourShows("en", 12, TextDateTimeSkeleton::Hour12Minute,
                                     "12:17\xE2\x80\xAFPM"));
    CHECK(CultureFieldsTestHourShows("en", 0, TextDateTimeSkeleton::Hour12Minute,
                                     "12:17\xE2\x80\xAF"
                                     "AM"));
}

TEST(CultureSkeletons_FormatArgumentsPickFields) {
    const DateTime wall = CultureFieldsTestTime(12, 24, 19);
    CHECK(CultureFieldsTestTextShows(
        CultureFieldsTestPicked.Format({{"When", TextWallClock{wall}}}), "Thu, Dec 24 19:17"));
    // 지역 시각으로 바꾸지 못하면 시각 칸에만 " UTC"가 붙는다.
    SystemAllocator allocator;
    const CultureRules rules = CultureFieldsTestRules("en");
    for (const DateTime utc : {DateTime::MinValue(), DateTime::MaxValue()}) {
        auto local = utc.TryToLocal();
        const DateTime shown = local ? local.Value() : utc;
        String expected(allocator);
        rules.FormatSkeleton(shown, TextDateTimeSkeleton::ShortMonthDayWeekday, expected);
        REQUIRE(expected.TryAppend(" "));
        rules.FormatSkeleton(shown, TextDateTimeSkeleton::Hour24Minute, expected);
        if (!local) {
            REQUIRE(expected.TryAppend(" UTC"));
        }

        CHECK(CultureFieldsTestTextShows(CultureFieldsTestPicked.Format({{"When", utc}}),
                                         expected.View()));
    }
}

TEST(CultureSkeletons_EveryCultureShowsEveryField) {
    // 모든 언어의 모든 skeleton과 시간대 표기가 나온다(비워 둔 이름을 패턴이 찾으면 Fatal이다).
    SystemAllocator allocator;
    String out(allocator);
    for (const detail::cldr::LocaleIndex& entry : detail::cldr::DateLocales) {
        const CultureRules rules = CultureFieldsTestRules(StringView(entry.key));
        for (int32 month = 1; month <= 12; ++month) {
            const DateTime wall = CultureFieldsTestTime(month, month * 2, month * 2 - 1);
            for (usize index = 0; index < TextDateTimeSkeletonCount; ++index) {
                out.Clear();
                rules.FormatSkeleton(wall, static_cast<TextDateTimeSkeleton>(index), out);
                CHECK(!out.View().IsEmpty());
            }

            for (const TextTimeStyle style : {TextTimeStyle::Long, TextTimeStyle::Full}) {
                for (const int64 minutes : {int64{-570}, int64{0}, int64{540}}) {
                    out.Clear();
                    rules.FormatTime(wall, TimeSpan::FromTicks(minutes * TimeSpan::TicksPerMinute),
                                     style, out);
                    CHECK(!out.View().IsEmpty());
                }
            }
        }
    }
}

} // namespace rocks
