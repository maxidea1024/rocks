#include "CldrDates.generated.h"
#include "CldrRules.generated.h"

#include <Core/Text/StringBuilder.h>
#include <Core/Time/DateTime.h>
#include <Localization/CultureRules.h>
#include <Platform/Fatal.h>

// 날짜·시각 표기다(Docs/Design/Localization 5.7절 "LZ8 구현 규칙"). CLDR 패턴을 앞에서부터 읽어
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
constexpr char CultureDatesQuote = '\'';
constexpr char CultureDatesNameSeparator = '|';

bool CultureDatesIsLetter(char value) noexcept {
    return (value >= 'a' && value <= 'z') || (value >= 'A' && value <= 'Z');
}

// 패턴 하나를 한 시각으로 내는 처리다.
class CultureDatesRenderer {
public:
    CultureDatesRenderer(const detail::cldr::DateProfile& dates,
                         const detail::cldr::NumberProfile& numbers, DateTime wall,
                         String& out) noexcept
        : dates_(dates), numbers_(numbers), wall_(wall), out_(out) {
        wall.GetDate(year_, month_, day_);
    }

    void Render(StringView pattern) noexcept {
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

private:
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

    // '|'로 이은 목록의 index번째 이름을 붙인다.
    void Name(const char* list, int32 index) noexcept {
        const StringView names(list);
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
            if (width <= CultureDatesTwoDigits) {
                Number(month_, width);
            } else {
                Name(width == CultureDatesTwoDigits + 1 ? dates_.shortMonths : dates_.months,
                     month_ - 1);
            }
            return;
        case 'd':
            Number(day_, width);
            return;
        case 'E':
        case 'c':
            Name(dates_.weekdays, static_cast<int32>(wall_.GetDayOfWeek()));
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
        default:
            break;
        }

        platform::Fatal("A CLDR date pattern has a field that is not supported");
    }

    const detail::cldr::DateProfile& dates_;
    const detail::cldr::NumberProfile& numbers_;
    DateTime wall_;
    String& out_;
    int32 year_ = 0;
    int32 month_ = 0;
    int32 day_ = 0;
};

} // namespace

void CultureRules::FormatDate(DateTime wall, TextDateStyle style, String& out) const noexcept {
    const detail::cldr::DateProfile& dates = detail::cldr::DateProfiles[formats_.dates];
    CultureDatesRenderer renderer(dates, detail::cldr::NumberProfiles[formats_.numbers], wall, out);
    renderer.Render(StringView(dates.datePatterns[static_cast<usize>(style)]));
}

void CultureRules::FormatTime(DateTime wall, TextTimeStyle style, String& out) const noexcept {
    const detail::cldr::DateProfile& dates = detail::cldr::DateProfiles[formats_.dates];
    CultureDatesRenderer renderer(dates, detail::cldr::NumberProfiles[formats_.numbers], wall, out);
    renderer.Render(StringView(dates.timePatterns[static_cast<usize>(style)]));
}

} // namespace rocks
