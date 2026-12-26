#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/CaseMapping.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Localization/TextDateTimeSkeleton.h>

// 언어 규칙이다(Docs/Design/Localization 5.5절 "LZ4a 구현 규칙"·5.7절): 기수·서수 복수 범주와
// 숫자·백분율·통화·날짜·시각·기간 표기. 표는 CLDR 49에서 생성했다(CldrRules.generated.h·
// CldrDates.generated.h·CldrCurrencies.generated.h — 정책 cldr-tables). 모든 함수는 전역 상태를
// 바꾸지 않아 어느 스레드에서 불러도 된다.
namespace rocks {

class CultureTag;
class DateTime;
class TextCurrency;
class TimeSpan;

// 복수 범주다(CLDR 순서 — 서식 문구 plural·selectordinal의 selector 이름은 PluralCategoryName).
// 예: rules.Cardinal(TextNumber::Signed(2)) == PluralCategory::Few(ru),
//     PluralCategoryName(PluralCategory::Few) == "few".
enum class PluralCategory : uint8 {
    Zero,
    One,
    Two,
    Few,
    Many,
    Other
};

// selector 이름이다("zero" … "other").
constexpr StringView PluralCategoryName(PluralCategory category) noexcept {
    switch (category) {
    case PluralCategory::Zero:
        return "zero";
    case PluralCategory::One:
        return "one";
    case PluralCategory::Two:
        return "two";
    case PluralCategory::Few:
        return "few";
    case PluralCategory::Many:
        return "many";
    case PluralCategory::Other:
        break;
    }

    return "other";
}

// 날짜 표기 길이다(CLDR dateFormats — 서식 문구 {When, date, medium}). en의 2026-12-24는 순서대로
// "12/24/26", "Dec 24, 2026", "December 24, 2026", "Thursday, December 24, 2026"이다.
enum class TextDateStyle : uint8 {
    Short,
    Medium,
    Long,
    Full
};

// 시각 표기 길이다(CLDR timeFormats — 서식 문구 {When, time, short}). Short는 분까지, Medium은
// 초까지, Long·Full은 초와 시간대까지다. 시간대는 이름이 아니라 GMT 표기다(5.9절). en의 19:17:05는
// 순서대로 "7:17 PM", "7:17:05 PM", "7:17:05 PM GMT+9", "7:17:05 PM GMT+09:00"이다.
enum class TextTimeStyle : uint8 {
    Short,
    Medium,
    Long,
    Full
};

// 실수의 표시 소수 자리 기본 최댓값과 받는 최댓값이다.
inline constexpr uint8 DefaultTextNumberMaxFractionDigits = 3;
inline constexpr uint8 MaxTextNumberFractionDigits = 15;

// 서식에 쓰는 숫자다. 정수는 그대로, 실수는 표시할 소수 자리와 함께 보관한다(CLDR 피연산자
// v·f를 정하려고 — 1.0을 minFractionDigits 1로 쓰면 "1.0"이고 en 기수 other다).
// minFractionDigits ≤ maxFractionDigits ≤ MaxTextNumberFractionDigits를 어기면 쓰는 함수가
// 계약 위반(Fatal)이다.
//
// 사용 예:
//   const TextNumber count = TextNumber::Signed(21);
//   const TextNumber ratio = TextNumber::Real(0.25);  // 소수 0–3자리
struct TextNumber {
    enum class Kind : uint8 {
        SignedInteger,
        UnsignedInteger,
        Real
    };

    Kind kind = Kind::SignedInteger;
    int64 signedValue = 0;
    uint64 unsignedValue = 0;
    double realValue = 0.0;
    uint8 minFractionDigits = 0;
    uint8 maxFractionDigits = DefaultTextNumberMaxFractionDigits;

    static constexpr TextNumber Signed(int64 value) noexcept {
        TextNumber number;
        number.kind = Kind::SignedInteger;
        number.signedValue = value;
        return number;
    }

    static constexpr TextNumber Unsigned(uint64 value) noexcept {
        TextNumber number;
        number.kind = Kind::UnsignedInteger;
        number.unsignedValue = value;
        return number;
    }

    static constexpr TextNumber Real(double value) noexcept {
        TextNumber number;
        number.kind = Kind::Real;
        number.realValue = value;
        return number;
    }
};

// 한 언어의 규칙이다: CLDR 생성 표의 숫자·날짜·통화 profile과 기수·서수 묶음을 가리키는 색인이라
// 할당하지 않고 복사가 싸며 여러 스레드에서 같이 써도 된다. 값은 Find·Root로만 만든다.
//
// 사용 예:
//   auto rules = CultureRules::Find(CultureTag::Parse("ru").Value());
//   rules.Value().Cardinal(TextNumber::Signed(21));       // One
//   String out(allocator);
//   rules.Value().FormatNumber(TextNumber::Real(1234.5), true, out);  // "1 234,5"
class ROCKS_LOCALIZATION_API CultureRules {
public:
    // culture의 규칙이다. 숫자·날짜 profile은 부모 사슬(BuildCultureChain) 단계 순서로, 기수·서수
    // 묶음은 확장형에서 subtag를 하나씩 떼고 마지막에 언어만으로 찾는다(ICU PluralRules와 같다 —
    // pt-AO는 pt 규칙, hi-Latn은 hi 규칙). 없으면 root(other만 — CLDR과 같다)다.
    // 예: Find(CultureTag::Parse("pt-AO").Value()).Value().Cardinal(TextNumber::Signed(0)) == One.
    // 오류: 빈 태그·pseudo 태그 InvalidArgument(pseudo는 원문 언어 규칙을 쓴다), 숫자 profile이
    // 사슬에 없음 NotFound(넣은 CLDR modern 범위 밖 언어 — 쓰는 쪽이 FindWithRootNumbers를 쓰고
    // 알린다), 사슬 오류(표에 없는 언어 Unsupported, CapacityExceeded) 그대로.
    static Result<CultureRules> Find(const CultureTag& culture) noexcept;

    // 숫자·날짜는 root 표기이고 기수·서수는 Find와 같은 찾기(subtag 떼기, 없으면 root)로 찾은
    // culture 규칙이다(5.6절 "LZ4b 구현 규칙"). Find가 NotFound인 언어(CLDR modern 밖 — 숫자
    // 데이터는 없지만 복수 규칙은 있다)에 쓴다. 해석 문맥이 이렇게 만들고 TextService가 경고한다.
    // 예:
    // FindWithRootNumbers(CultureTag::Parse("mt").Value()).Value().Cardinal(TextNumber::Signed(2))
    //     == PluralCategory::Two, FormatNumber(Signed(1234))는 "1,234".
    // 오류: 빈 태그·pseudo 태그 InvalidArgument, likely subtags 표에 없는 언어 Unsupported.
    static Result<CultureRules> FindWithRootNumbers(const CultureTag& culture) noexcept;

    // 화면 문구가 쓰는 culture 규칙이다(5.6절 "LZ4b 구현 규칙" — 해석 문맥과 번역문 복수 범주
    // 검사(7.9절 규칙 13)가 같은 길로 고르게 한 곳에 둔다): Find, NotFound면 FindWithRootNumbers,
    // likely subtags 표에 없는 언어(Unsupported)면 Root. rootNumbers는 숫자가 root 표기인지(뒤의
    // 둘)를 돌려준다. 예: FindForText(mt, rootNumbers)는 mt 복수 규칙·root 숫자이고 rootNumbers가
    // 참, FindForText(xx, rootNumbers)는 Root. 오류: 빈 태그·pseudo 태그 InvalidArgument(pseudo는
    // 원문 언어 규칙을 쓴다), 그 밖의 Find 오류(CapacityExceeded) 그대로. 실패하면 rootNumbers는
    // 그대로다.
    static Result<CultureRules> FindForText(const CultureTag& culture, bool& rootNumbers) noexcept;

    // CLDR root(und)다: latn 숫자, 소수점 ".", 묶음 ",", 음수 "-", 묶음 3·3, 최소 묶음 1, 기수·서수
    // other만, 날짜 "2026-12-24"·시각 "19:17". 예: Root().FormatNumber(TextNumber::Real(-1234.5),
    // true, out) → "-1,234.5".
    static CultureRules Root() noexcept;

    // 표기 데이터가 있는 언어 태그를 모두 out에 둔다(out을 먼저 비운다, 태그 byte 순 — 서식 언어
    // 고르기 화면의 후보, 8.8절). 대표 문자 체계는 줄이고 대표 지역은 부모 태그로 나온다:
    // "ko"(ko-KR), "en-GB", "zh-Hant"(zh-TW), "zh-HK". 여기 없는 지역(en-KR)도 Find는 부모 사슬로
    // 찾는다. 오류: 할당 실패(out은 비어 있다). 예: Array<CultureTag> cultures(allocator); auto
    // listed = CultureRules::ListCultures(cultures);
    static Result<void> ListCultures(Array<CultureTag>& out) noexcept;

    // 이 규칙의 기수·서수·대소문자에 formats의 표기(숫자·날짜·통화)를 붙인 규칙이다(8.8절 — 화면
    // 언어와 서식 언어를 따로 고른 문맥). 예: ru.WithFormatsOf(en)은 5를 Many로 고르고 1234.5를
    // "1,234.5"로 쓴다.
    CultureRules WithFormatsOf(const CultureRules& formats) const noexcept;

    // 기수(plural)·서수(selectordinal) 범주다. FormatNumber와 같은 반올림 결과(보이는 값)로 고른다.
    // NaN·무한대는 Other다. 예(en): Cardinal(Real(1.0))는 One("1"), 소수 1자리로 보이면
    // Other("1.0"), Ordinal(Signed(22))는 Two.
    PluralCategory Cardinal(const TextNumber& value) const noexcept;
    PluralCategory Ordinal(const TextNumber& value) const noexcept;

    // value를 이 언어 표기로 out에 덧붙인다. grouping이 거짓이면 묶음 기호가 없다(::group-off).
    // 실패하지 않는다(out의 할당 실패는 Fatal — 4.8절).
    void FormatNumber(const TextNumber& value, bool grouping, String& out) const noexcept;

    // 비율을 이 언어의 백분율 표기로 out에 덧붙인다(UE FText::AsPercent — 100을 곱하고 정수로
    // 반올림한다). 기호 자리·띄어쓰기·묶음은 CLDR 백분율 패턴이다. ratio의 소수 자리 설정은 쓰지
    // 않는다. 예: FormatPercent(TextNumber::Real(0.25), out)은 en "25%", tr "%25". 실패하지
    // 않는다(할당 실패는 Fatal).
    void FormatPercent(const TextNumber& ratio, String& out) const noexcept;

    // 금액을 이 언어의 통화 표기로 out에 덧붙인다(UE FText::AsCurrency). 소수 자리는 통화가 정하고
    // (JPY 0, USD 2, KWD 3), 기호·자리·부호는 이 언어의 것이다. 표에 없는 통화는 코드 그대로, 소수
    // 두 자리다. 실패하지 않는다(할당 실패는 Fatal).
    //
    // 사용 예:
    //   auto price = TextCurrency::TryFromMinorUnits(-1099, 2, "USD");
    //   rules.FormatCurrency(price.Value(), out);  // en "-$10.99", de "-10,99 $"
    void FormatCurrency(const TextCurrency& amount, String& out) const noexcept;

    // 기간을 "분:초", 한 시간 이상이면 "시:분:초"로 out에 덧붙인다(UE FText::AsTimespan). 초 아래는
    // 버리고, 음수는 앞에 부호를 붙인다. 구분자와 숫자는 이 언어의 것이다. 예: 3,723초는 en
    // "1:02:03", da "1.02.03". 실패하지 않는다(할당 실패는 Fatal).
    void FormatDuration(TimeSpan span, String& out) const noexcept;

    // 벽시계 날짜·시각을 이 언어 표기로 out에 덧붙인다(그레고리력, 5.7절). 시간대를 바꾸지 않으므로
    // UTC 값은 먼저 DateTime::TryToLocal로 바꾼다(서식 인자는 해석이 바꾼다). 실패하지
    // 않는다(할당 실패는 Fatal).
    //
    // 사용 예:
    //   rules.FormatDate(local, TextDateStyle::Medium, out);  // en "Dec 24, 2026"
    //   rules.FormatTime(local, TextTimeStyle::Short, out);   // ko "오후 7:17"
    void FormatDate(DateTime wall, TextDateStyle style, String& out) const noexcept;
    // 시간대를 모르는 시각이라 Long·Full도 Medium으로 쓴다.
    void FormatTime(DateTime wall, TextTimeStyle style, String& out) const noexcept;

    // 시간대를 아는 벽시계 시각이다. utcOffset은 벽시계에서 UTC를 뺀 값이고 Long·Full이 분까지
    // 보인다(초는 버린다). 예: utcOffset이 9시간이면 en Long "7:17:05 PM GMT+9".
    void FormatTime(DateTime wall, TimeSpan utcOffset, TextTimeStyle style,
                    String& out) const noexcept;

    // 고른 칸만 이 언어의 순서로 쓴다(5.9절). 예: ShortMonthDay는 en "Dec 24", ko "12월 24일".
    void FormatSkeleton(DateTime wall, TextDateTimeSkeleton skeleton, String& out) const noexcept;

    // 화면에 보일 글자를 이 언어의 규칙으로 대문자·소문자로 바꿔 out에 덧붙인다(5.10절 — UE
    // FText::ToUpper·ToLower). 언어 규칙은 tr·az·lt·el·hy가 다르고 나머지는 같다. 글자 수가 바뀔 수
    // 있다(ß → SS). 파일 이름·식별자 비교에는 쓰지 않는다(언어마다 다르다). 오류: 잘못된 UTF-8
    // InvalidArgument, 64 MiB 초과 Overflow, 할당 실패(out은 그대로다).
    //
    // 사용 예:
    //   String title(allocator);
    //   auto made = context.Rules().TryToUpper("diz", title);  // tr "DİZ", en "DIZ"
    Result<void> TryToUpper(StringView text, String& out) const noexcept;
    Result<void> TryToLower(StringView text, String& out) const noexcept;

    // 그 묶음에 있는 범주다(Zero → Other 순, Other는 늘 있다). 정적 표를 가리킨다.
    Span<const PluralCategory> CardinalCategories() const noexcept;
    Span<const PluralCategory> OrdinalCategories() const noexcept;

    bool operator==(const CultureRules&) const noexcept = default;

private:
    // 부모 사슬로 찾는 표기 profile의 색인이다(기본값은 root).
    struct Formats {
        uint16 numbers = 0;
        uint16 dates = 0;
        uint16 currencies = 0;

        bool operator==(const Formats&) const noexcept = default;
    };

    CultureRules(const Formats& formats, uint16 cardinal, uint16 ordinal,
                 CaseMappingLanguage casing) noexcept
        : formats_(formats), cardinal_(cardinal), ordinal_(ordinal), casing_(casing) {
    }

    // 표기 profile에 culture의 기수·서수 묶음과 대소문자 규칙을 찾아
    // 붙인다(Find·FindWithRootNumbers 공용).
    static Result<CultureRules> WithPlurals(const CultureTag& culture,
                                            const Formats& formats) noexcept;

    Formats formats_;
    uint16 cardinal_;
    uint16 ordinal_;
    CaseMappingLanguage casing_;
};

} // namespace rocks
