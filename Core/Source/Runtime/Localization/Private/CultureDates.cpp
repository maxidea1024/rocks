#include "CldrDates.generated.h"
#include "CldrRules.generated.h"

#include <Core/Text/StringBuilder.h>
#include <Core/Time/DateTime.h>
#include <Core/Time/TimeSpan.h>
#include <Localization/CultureRules.h>
#include <Platform/Fatal.h>

// 날짜·시각 표기다(Docs/Design/Localization 5.7절·5.9절). CLDR 패턴을 앞에서부터 읽어
// 필드(같은 글자가 이어진 것)는 값으로 바꾸고 나머지는 글자 그대로 낸다. 패턴의 필드와 이름
// 목록은 생성기가 검사했으므로 여기서 모르는 것은 표가 깨진 것이다(Fatal).
namespace rocks {

namespace {

// 연도(최대 4자리)까지의 십진 숫자 버퍼 크기다.
constexpr usize CultureDatesNumberBytes = 12;
// yy가 보이는 해의 나머지 수다.
constexpr int32 CultureDatesCentury = 100;
constexpr int32 CultureDatesHalfDayHours = 12;
constexpr usize CultureDatesTwoDigits = 2;
// 이름 필드의 글자 수다(MMM·MMMM·MMMMM — UTS #35).
constexpr usize CultureDatesShortName = 3;
constexpr usize CultureDatesLongName = 4;
constexpr usize CultureDatesNarrowName = 5;
// 긴 GMT 표기(zzzz)의 글자 수다.
constexpr usize CultureDatesLongZone = 4;
constexpr int64 CultureDatesMinutesPerHour = 60;
constexpr char CultureDatesQuote = '\'';
constexpr char CultureDatesNameSeparator = '|';

bool CultureDatesIsLetter(char value) noexcept {
    return (value >= 'a' && value <= 'z') || (value >= 'A' && value <= 'Z');
}

// 생성 표의 skeleton이 enum과 같은 순서인지 본다(번호로 표를 읽는다).
consteval bool CultureDatesSkeletonsMatch() noexcept {
    constexpr usize Count = sizeof(detail::cldr::DateTimeSkeletonNames) /
                            sizeof(detail::cldr::DateTimeSkeletonNames[0]);
    if (Count != TextDateTimeSkeletonCount) {
        return false;
    }

    for (usize index = 0; index < Count; ++index) {
        if (StringView(detail::cldr::DateTimeSkeletonNames[index]) !=
            TextDateTimeSkeletonNames[index]) {
            return false;
        }
    }

    return true;
}

static_assert(CultureDatesSkeletonsMatch(),
              "TextDateTimeSkeleton does not match the generated date tables");

// 패턴 하나를 한 시각으로 내는 처리다.
class CultureDatesRenderer {
public:
    CultureDatesRenderer(const detail::cldr::DateProfile& dates,
                         const detail::cldr::NumberProfile& numbers, DateTime wall,
                         TimeSpan utcOffset, String& out) noexcept
        : dates_(dates), numbers_(numbers), wall_(wall), utcOffset_(utcOffset), out_(out) {
        wall.GetDate(year_, month_, day_);
    }

    // pattern은 DatePatterns의 번호다.
    void Render(uint16 pattern) noexcept {
        RenderText(StringView(detail::cldr::DatePatterns[pattern]));
    }

private:
    void RenderText(StringView pattern) noexcept {
        const char* data = pattern.Data();
        const usize size = pattern.ByteCount();
        bool quoted = false;
        usize index = 0;
        while (index < size) {
            const char value = data[index];
            usize end = index + 1;
            if (value == CultureDatesQuote) {
                // ''는 인용 안팎에서 따옴표 글자다.
                if (end < size && data[end] == CultureDatesQuote) {
                    Append(StringView(data + index, 1));
                    ++end;
                } else {
                    quoted = !quoted;
                }
            } else if (quoted || !CultureDatesIsLetter(value)) {
                while (end < size && data[end] != CultureDatesQuote &&
                       (quoted || !CultureDatesIsLetter(data[end]))) {
                    ++end;
                }

                Append(StringView(data + index, end - index));
            } else {
                while (end < size && data[end] == value) {
                    ++end;
                }

                Field(value, end - index);
            }

            index = end;
        }
    }

    void Append(StringView text) noexcept {
        if (!out_.TryAppend(text)) {
            platform::Fatal("Text date output could not be allocated");
        }
    }

    // value를 이 언어의 숫자로 최소 width자리까지 0을 채워 붙인다.
    void Number(int32 value, usize width) noexcept {
        char storage[CultureDatesNumberBytes];
        FixedStringBuilder text{Span<char>(storage)};
        if (!text.TryAppendFormat("{}", value)) {
            platform::Fatal("Text date number could not be formatted");
        }

        const StringView digits = text.View();
        for (usize count = digits.ByteCount(); count < width; ++count) {
            Digit(0);
        }

        for (usize index = 0; index < digits.ByteCount(); ++index) {
            Digit(static_cast<usize>(digits.Data()[index] - '0'));
        }
    }

    void Digit(usize digit) noexcept {
        Append(
            StringView(numbers_.digits + digit * numbers_.digitBytes, usize{numbers_.digitBytes}));
    }

    // DateNames의 list번 목록('|'로 이은 것)에서 index번째 이름을 붙인다.
    void Name(uint16 list, int32 index) noexcept {
        const StringView names(detail::cldr::DateNames[list]);
        usize begin = 0;
        for (usize end = 0; end <= names.ByteCount(); ++end) {
            if (end != names.ByteCount() && names.Data()[end] != CultureDatesNameSeparator) {
                continue;
            }

            if (index == 0 && end != begin) {
                Append(StringView(names.Data() + begin, end - begin));
                return;
            }

            --index;
            begin = end + 1;
        }

        platform::Fatal("A CLDR date pattern uses a name that its profile does not have");
    }

    void Field(char field, usize width) noexcept {
        switch (field) {
        case 'y':
            Number(width == CultureDatesTwoDigits ? year_ % CultureDatesCentury : year_, width);
            return;
        case 'M':
            Month(width, dates_.shortMonths, dates_.months, dates_.narrowMonths);
            return;
        case 'L':
            Month(width, dates_.shortAloneMonths, dates_.aloneMonths, dates_.narrowAloneMonths);
            return;
        case 'd':
            Number(day_, width);
            return;
        case 'E':
            Weekday(width == CultureDatesLongName ? dates_.weekdays : dates_.shortWeekdays);
            return;
        case 'c':
            if (width == CultureDatesShortName) {
                Weekday(dates_.shortAloneWeekdays);
            } else {
                Weekday(width == CultureDatesLongName ? dates_.aloneWeekdays
                                                      : dates_.shortestAloneWeekdays);
            }

            return;
        case 'G':
            Name(dates_.era, 0);
            return;
        case 'H':
            Number(wall_.Hour(), width);
            return;
        case 'h': {
            const int32 hour = wall_.Hour() % CultureDatesHalfDayHours;
            Number(hour == 0 ? CultureDatesHalfDayHours : hour, width);
            return;
        }
        case 'K':
            Number(wall_.Hour() % CultureDatesHalfDayHours, width);
            return;
        case 'm':
            Number(wall_.Minute(), width);
            return;
        case 's':
            Number(wall_.Second(), width);
            return;
        case 'a':
            Name(dates_.halfDays, wall_.Hour() < CultureDatesHalfDayHours ? 0 : 1);
            return;
        case 'B':
            Name(dates_.hourPeriods, wall_.Hour());
            return;
        case 'z':
            Zone(width == CultureDatesLongZone);
            return;
        default:
            break;
        }

        platform::Fatal("A CLDR date pattern has a field that is not supported");
    }

    // 달이다. 두 자리까지는 숫자이고 그 위는 폭마다 다른 이름 목록이다.
    void Month(usize width, uint16 shortNames, uint16 longNames, uint16 narrowNames) noexcept {
        if (width <= CultureDatesTwoDigits) {
            Number(month_, width);
        } else if (width == CultureDatesNarrowName) {
            Name(narrowNames, month_ - 1);
        } else {
            Name(width == CultureDatesShortName ? shortNames : longNames, month_ - 1);
        }
    }

    void Weekday(uint16 names) noexcept {
        Name(names, static_cast<int32>(wall_.GetDayOfWeek()));
    }

    // 지역화한 GMT 표기다(5.9절 — ICU TimeZoneFormat과 같은 꼴이되 초 단위 차이는
    // 버린다). 짧은 꼴은 시가 한 자리부터이고 분이 0이면 뺀다.
    void Zone(bool longForm) noexcept {
        const detail::cldr::ZoneFormat& format = detail::cldr::ZoneFormats[dates_.zone];
        const int64 total = utcOffset_.Ticks() / TimeSpan::TicksPerMinute;
        if (total == 0) {
            Append(StringView(format.zero));
            return;
        }

        const int64 magnitude = total < 0 ? -total : total;
        const auto hours = static_cast<int32>(magnitude / CultureDatesMinutesPerHour);
        const auto minutes = static_cast<int32>(magnitude % CultureDatesMinutesPerHour);
        Append(StringView(format.before));
        Append(StringView(total < 0 ? format.negative : format.positive));
        Number(hours, longForm ? CultureDatesTwoDigits : 1);
        if (longForm || minutes != 0) {
            Append(StringView(format.separator));
            Number(minutes, CultureDatesTwoDigits);
            Append(StringView(total < 0 ? format.negativeEnd : format.positiveEnd));
        }

        Append(StringView(format.after));
    }

    const detail::cldr::DateProfile& dates_;
    const detail::cldr::NumberProfile& numbers_;
    DateTime wall_;
    TimeSpan utcOffset_;
    String& out_;
    int32 year_ = 0;
    int32 month_ = 0;
    int32 day_ = 0;
};

} // namespace

void CultureRules::FormatDate(DateTime wall, TextDateStyle style, String& out) const noexcept {
    const detail::cldr::DateProfile& dates = detail::cldr::DateProfiles[formats_.dates];
    CultureDatesRenderer renderer(dates, detail::cldr::NumberProfiles[formats_.numbers], wall,
                                  TimeSpan(), out);
    renderer.Render(dates.datePatterns[static_cast<usize>(style)]);
}

void CultureRules::FormatTime(DateTime wall, TextTimeStyle style, String& out) const noexcept {
    // 시간대를 모르므로 시간대가 드는 두 스타일은 Medium이다(5.9절).
    const bool zoned = style == TextTimeStyle::Long || style == TextTimeStyle::Full;
    FormatTime(wall, TimeSpan(), zoned ? TextTimeStyle::Medium : style, out);
}

void CultureRules::FormatTime(DateTime wall, TimeSpan utcOffset, TextTimeStyle style,
                              String& out) const noexcept {
    const detail::cldr::DateProfile& dates = detail::cldr::DateProfiles[formats_.dates];
    CultureDatesRenderer renderer(dates, detail::cldr::NumberProfiles[formats_.numbers], wall,
                                  utcOffset, out);
    renderer.Render(dates.timePatterns[static_cast<usize>(style)]);
}

void CultureRules::FormatSkeleton(DateTime wall, TextDateTimeSkeleton skeleton,
                                  String& out) const noexcept {
    const detail::cldr::DateProfile& dates = detail::cldr::DateProfiles[formats_.dates];
    CultureDatesRenderer renderer(dates, detail::cldr::NumberProfiles[formats_.numbers], wall,
                                  TimeSpan(), out);
    renderer.Render(dates.skeletons[static_cast<usize>(skeleton)]);
}

} // namespace rocks
