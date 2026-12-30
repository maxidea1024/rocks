#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>

namespace rocks {

// 날짜·시각에서 보일 칸이다(Docs/Design/Localization 5.9절). 칸만 고르고, 순서와 사이 글자는 언어가
// 정한다. 서식 문구에서는 뒤에 적은 CLDR 이름을 쓴다({When, date, ::yMMMd}·{When, time, ::Hm}).
// 앞의 것들(FirstTimeSkeleton 전)은 date 자리, 나머지는 time 자리의 이름이다. 순서는 생성 표와
// 같다(CultureDates.cpp가 컴파일 때 맞춰 본다).
//
// 사용 예(en, 2026-12-24 19:17:05):
//   YearShortMonthDay "Dec 24, 2026", MonthDayWeekday "Thu, 12/24", LongWeekday "Thursday",
//   Hour24Minute "19:17"
enum class TextDateTimeSkeleton : uint8 {
    Year,                     // y
    YearMonth,                // yM
    YearMonthDay,             // yMd
    YearMonthDayWeekday,      // yMEd
    YearShortMonth,           // yMMM
    YearShortMonthDay,        // yMMMd
    YearShortMonthDayWeekday, // yMMMEd
    YearLongMonth,            // yMMMM
    YearLongMonthDay,         // yMMMMd
    YearLongMonthDayWeekday,  // yMMMMEd
    MonthDay,                 // Md
    MonthDayWeekday,          // MEd
    ShortMonth,               // MMM
    ShortMonthDay,            // MMMd
    ShortMonthDayWeekday,     // MMMEd
    LongMonth,                // MMMM
    LongMonthDay,             // MMMMd
    LongMonthDayWeekday,      // MMMMEd
    DayWeekday,               // Ed
    ShortWeekday,             // E
    LongWeekday,              // EEEE
    Hour12,                   // h
    Hour12Minute,             // hm
    Hour12MinuteSecond,       // hms
    Hour24,                   // H
    Hour24Minute,             // Hm
    Hour24MinuteSecond,       // Hms
    MinuteSecond              // ms
};

// time 자리의 첫 이름이다. 이 앞은 모두 date 자리의 이름이다.
inline constexpr TextDateTimeSkeleton FirstTimeSkeleton = TextDateTimeSkeleton::Hour12;

// TextDateTimeSkeleton 순서의 CLDR 이름이다.
inline constexpr StringView TextDateTimeSkeletonNames[] = {
    "y",    "yM",  "yMd", "yMEd", "yMMM",  "yMMMd", "yMMMEd", "yMMMM",  "yMMMMd", "yMMMMEd",
    "Md",   "MEd", "MMM", "MMMd", "MMMEd", "MMMM",  "MMMMd",  "MMMMEd", "Ed",     "E",
    "EEEE", "h",   "hm",  "hms",  "H",     "Hm",    "Hms",    "ms"};
inline constexpr usize TextDateTimeSkeletonCount =
    sizeof(TextDateTimeSkeletonNames) / sizeof(TextDateTimeSkeletonNames[0]);
static_assert(TextDateTimeSkeletonCount ==
              static_cast<usize>(TextDateTimeSkeleton::MinuteSecond) + 1);

} // namespace rocks
