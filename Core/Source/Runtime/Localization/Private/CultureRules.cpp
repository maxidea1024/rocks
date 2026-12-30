#include "CldrCurrencies.generated.h"
#include "CldrDates.generated.h"
#include "CldrRules.generated.h"
#include "LocalizationInternal.h"

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Algorithms.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Time/TimeSpan.h>
#include <Localization/CultureRules.h>
#include <Localization/CultureTag.h>
#include <Localization/TextCurrency.h>
#include <Platform/Fatal.h>

// 언어 규칙(Docs/Design/Localization 5.5절 "LZ4a 구현 규칙"). 숫자를 표시 직전의 십진 조각으로
// 나누고(반올림 포함), 같은 조각으로 복수 피연산자와 표기를 만든다. 표는 CldrRules.generated.h다.
namespace rocks {

namespace {

// 숫자 조각의 버퍼 크기다(double의 가장 큰 고정 소수점 표기 309자리 + 소수 15자리 + 부호·점).
constexpr usize CultureRulesNumberBytes = 400;
// 정수 인자에 채우는 소수 0이다(minFractionDigits만큼 앞에서 자른다).
constexpr StringView CultureRulesZeros = "000000000000000";
static_assert(CultureRulesZeros.ByteCount() == MaxTextNumberFractionDigits);
// 나머지(%)를 계산하는 정수부 끝 자리 수다(생성 표 PluralOperands::iLow와 같다).
constexpr usize CultureRulesModuloDigits = 18;
constexpr uint64 CultureRulesDecimalBase = 10;
// 비율을 백분율로 바꾸는 배수다.
constexpr int64 CultureRulesPercentScale = 100;
constexpr uint64 CultureRulesSecondsPerMinute = 60;
constexpr uint64 CultureRulesSecondsPerHour = 3600;
// 통화 앞뒤 글자에서 기호 자리를 나타내는 ¤(U+00A4)와 부호 자리다.
constexpr StringView CultureRulesCurrencyMark = "\xC2\xA4";
constexpr char CultureRulesMinusMark = '-';
// 글자로 끝나는 통화 기호와 숫자 사이의 비분리 공백(U+00A0)이다(CLDR currencySpacing).
constexpr StringView CultureRulesCurrencySpace = "\xC2\xA0";
// 생성 표의 root 색인이다(profile·기수·서수 모두 0).
constexpr uint16 CultureRulesRootIndex = 0;

// 숫자를 표시 직전의 조각으로 나눈 것이다(부호 없는 정수부 숫자열, 소수부 숫자열, 부호).
struct CultureRulesDigits {
    char storage[CultureRulesNumberBytes];
    StringView integer;
    StringView fraction;
    bool negative = false;
    bool finite = true;
    bool nan = false;
};

// value를 digits 자리 고정 소수점으로 text에 쓴다(서식 문자열은 컴파일 때 검사하므로 자리마다
// 하나).
bool CultureRulesAppendFixed(FixedStringBuilder& text, double value, uint8 digits) noexcept {
    switch (digits) {
    case 0:
        return text.TryAppendFormat("{:.0f}", value).IsOk();
    case 1:
        return text.TryAppendFormat("{:.1f}", value).IsOk();
    case 2:
        return text.TryAppendFormat("{:.2f}", value).IsOk();
    case 3:
        return text.TryAppendFormat("{:.3f}", value).IsOk();
    case 4:
        return text.TryAppendFormat("{:.4f}", value).IsOk();
    case 5:
        return text.TryAppendFormat("{:.5f}", value).IsOk();
    case 6:
        return text.TryAppendFormat("{:.6f}", value).IsOk();
    case 7:
        return text.TryAppendFormat("{:.7f}", value).IsOk();
    case 8:
        return text.TryAppendFormat("{:.8f}", value).IsOk();
    case 9:
        return text.TryAppendFormat("{:.9f}", value).IsOk();
    case 10:
        return text.TryAppendFormat("{:.10f}", value).IsOk();
    case 11:
        return text.TryAppendFormat("{:.11f}", value).IsOk();
    case 12:
        return text.TryAppendFormat("{:.12f}", value).IsOk();
    case 13:
        return text.TryAppendFormat("{:.13f}", value).IsOk();
    case 14:
        return text.TryAppendFormat("{:.14f}", value).IsOk();
    case MaxTextNumberFractionDigits:
        return text.TryAppendFormat("{:.15f}", value).IsOk();
    default:
        break;
    }

    platform::Fatal("Text number fraction digits are out of range");
}

void CultureRulesSplit(const TextNumber& value, CultureRulesDigits& parts) noexcept {
    if (value.minFractionDigits > value.maxFractionDigits ||
        value.maxFractionDigits > MaxTextNumberFractionDigits) {
        platform::Fatal("Text number fraction digits break min <= max <= 15");
    }

    FixedStringBuilder text{Span<char>(parts.storage)};
    bool formatted = true;
    if (value.kind == TextNumber::Kind::SignedInteger) {
        formatted = text.TryAppendFormat("{}", value.signedValue).IsOk();
    } else if (value.kind == TextNumber::Kind::UnsignedInteger) {
        formatted = text.TryAppendFormat("{}", value.unsignedValue).IsOk();
    } else {
        const double real = value.realValue;
        if (real != real) {
            parts.finite = false;
            parts.nan = true;
            return;
        }

        if (real > NumericLimits<double>::Max() || real < NumericLimits<double>::Lowest()) {
            parts.finite = false;
            parts.negative = real < 0;
            return;
        }

        formatted = CultureRulesAppendFixed(text, real, value.maxFractionDigits);
    }

    if (!formatted) {
        platform::Fatal("Text number could not be formatted");
    }

    StringView view = text.View();
    if (!view.IsEmpty() && view.Data()[0] == '-') {
        parts.negative = true;
        view = StringView(view.Data() + 1, view.ByteCount() - 1);
    }

    usize point = view.ByteCount();
    for (usize index = 0; index < view.ByteCount(); ++index) {
        if (view.Data()[index] == '.') {
            point = index;
            break;
        }
    }

    parts.integer = StringView(view.Data(), point);
    if (point == view.ByteCount()) {
        // 정수(또는 소수 0자리 실수)는 minFractionDigits만큼 0을 보인다.
        parts.fraction = StringView(CultureRulesZeros.Data(), value.minFractionDigits);
        return;
    }

    // 끝 0은 minFractionDigits까지 뗀다. 반올림해 0이 된 음수(-0.0001 → -0)는 부호를 둔다(5.6절).
    usize end = view.ByteCount();
    while (end > point + 1 + value.minFractionDigits && view.Data()[end - 1] == '0') {
        --end;
    }

    parts.fraction = StringView(view.Data() + point + 1, end - point - 1);
}

uint64 CultureRulesDigitsValue(StringView digits) noexcept {
    uint64 value = 0;
    for (usize index = 0; index < digits.ByteCount(); ++index) {
        value = value * CultureRulesDecimalBase + static_cast<uint64>(digits.Data()[index] - '0');
    }

    return value;
}

detail::cldr::PluralOperands CultureRulesOperands(const CultureRulesDigits& parts) noexcept {
    detail::cldr::PluralOperands operands{};
    const StringView integer = parts.integer;
    uint64 whole = 0;
    bool saturated = false;
    for (usize index = 0; index < integer.ByteCount(); ++index) {
        const uint64 digit = static_cast<uint64>(integer.Data()[index] - '0');
        if (whole > (NumericLimits<uint64>::Max() - digit) / CultureRulesDecimalBase) {
            saturated = true;
            break;
        }

        whole = whole * CultureRulesDecimalBase + digit;
    }

    operands.i = saturated ? NumericLimits<uint64>::Max() : whole;
    const usize lowStart = integer.ByteCount() > CultureRulesModuloDigits
                               ? integer.ByteCount() - CultureRulesModuloDigits
                               : 0;
    operands.iLow = CultureRulesDigitsValue(
        StringView(integer.Data() + lowStart, integer.ByteCount() - lowStart));

    usize trimmed = parts.fraction.ByteCount();
    while (trimmed > 0 && parts.fraction.Data()[trimmed - 1] == '0') {
        --trimmed;
    }

    operands.v = parts.fraction.ByteCount();
    operands.f = CultureRulesDigitsValue(parts.fraction);
    operands.w = trimmed;
    operands.t = CultureRulesDigitsValue(StringView(parts.fraction.Data(), trimmed));
    operands.integer = operands.f == 0;
    return operands;
}

// key와 같은 키의 색인이다(표는 key byte 순 정렬). 없으면 null이다.
const detail::cldr::LocaleIndex* CultureRulesFindKey(Span<const detail::cldr::LocaleIndex> table,
                                                     StringView key) noexcept {
    usize low = 0;
    usize high = table.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        const int order = StringView::CompareBytes(StringView(table[middle].key), key);
        if (order == 0) {
            return &table[middle];
        }

        if (order < 0) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return nullptr;
}

void CultureRulesAppend(String& out, StringView text) noexcept {
    if (!out.TryAppend(text)) {
        platform::Fatal("Text number output could not be allocated");
    }
}

// 묶음 크기다. primary가 0이면 묶지 않는다.
struct CultureRulesGrouping {
    uint8 primary = 0;
    uint8 secondary = 0;
};

// 정수부 숫자 index 앞에 묶음 기호가 오는지다(오른쪽 끝에서 primary, 그 뒤 secondary마다).
bool CultureRulesGroupsBefore(usize index, usize count, CultureRulesGrouping grouping) noexcept {
    const usize remaining = count - index;
    return index > 0 && remaining >= grouping.primary &&
           (remaining - grouping.primary) % grouping.secondary == 0;
}

void CultureRulesAppendDigits(String& out, StringView digits,
                              const detail::cldr::NumberProfile& profile,
                              CultureRulesGrouping grouping) noexcept {
    const usize count = digits.ByteCount();
    const bool grouped = grouping.primary != 0 && count >= static_cast<usize>(grouping.primary) +
                                                               profile.minimumGroupingDigits;
    for (usize index = 0; index < count; ++index) {
        if (grouped && CultureRulesGroupsBefore(index, count, grouping)) {
            CultureRulesAppend(out, StringView(profile.group));
        }

        const usize digit = static_cast<usize>(digits.Data()[index] - '0');
        CultureRulesAppend(
            out, StringView(profile.digits + digit * profile.digitBytes, profile.digitBytes));
    }
}

// 부호를 뺀 숫자(조각이 유한하지 않으면 그 기호)를 붙인다.
void CultureRulesAppendMagnitude(String& out, const CultureRulesDigits& parts,
                                 const detail::cldr::NumberProfile& profile,
                                 CultureRulesGrouping grouping) noexcept {
    if (!parts.finite) {
        CultureRulesAppend(out, StringView(parts.nan ? profile.nan : profile.infinity));
        return;
    }

    CultureRulesAppendDigits(out, parts.integer, profile, grouping);
    if (!parts.fraction.IsEmpty()) {
        CultureRulesAppend(out, StringView(profile.decimal));
        CultureRulesAppendDigits(out, parts.fraction, profile, CultureRulesGrouping{});
    }
}

// 10^digits다(digits ≤ MaxTextNumberFractionDigits).
uint64 CultureRulesPowerOfTen(uint8 digits) noexcept {
    uint64 power = 1;
    for (uint8 index = 0; index < digits; ++index) {
        power *= CultureRulesDecimalBase;
    }

    return power;
}

// 가장 작은 단위의 정수 금액(통화 1이 10^unitDigits)을 소수 shownDigits자리 조각으로 나눈다. 남는
// 자리는 가장 가까운 짝수로 반올림한다(실수 쪽 고정 소수점 서식과 같다).
void CultureRulesSplitUnits(int64 units, uint8 unitDigits, uint8 shownDigits,
                            CultureRulesDigits& parts) noexcept {
    parts.negative = units < 0;
    uint64 magnitude =
        parts.negative ? uint64{0} - static_cast<uint64>(units) : static_cast<uint64>(units);
    uint8 scale = unitDigits;
    if (scale > shownDigits) {
        const uint64 dropped = CultureRulesPowerOfTen(static_cast<uint8>(scale - shownDigits));
        const uint64 rest = magnitude % dropped;
        magnitude /= dropped;
        if (rest > dropped / 2 || (rest == dropped / 2 && magnitude % 2 != 0)) {
            ++magnitude;
        }

        scale = shownDigits;
    }

    const uint64 one = CultureRulesPowerOfTen(scale);
    FixedStringBuilder text{Span<char>(parts.storage)};
    bool formatted = text.TryAppendFormat("{}", magnitude / one).IsOk();
    const usize integerBytes = text.View().ByteCount();
    for (uint64 place = one / CultureRulesDecimalBase; place != 0;
         place /= CultureRulesDecimalBase) {
        formatted = formatted &&
                    text.TryAppendFormat("{}", magnitude / place % CultureRulesDecimalBase).IsOk();
    }

    formatted =
        formatted &&
        text.TryAppend(StringView(CultureRulesZeros.Data(), usize{shownDigits} - scale)).IsOk();
    if (!formatted) {
        platform::Fatal("Text currency amount could not be formatted");
    }

    const StringView view = text.View();
    parts.integer = StringView(view.Data(), integerBytes);
    parts.fraction = StringView(view.Data() + integerBytes, view.ByteCount() - integerBytes);
}

// code 순으로 정렬한 통화 표에서 code의 항목을 찾는다. 없으면 null이다.
template <typename Entry>
const Entry* CultureRulesFindCurrency(Span<const Entry> table, StringView code) noexcept {
    usize low = 0;
    usize high = table.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        const int order =
            StringView::CompareBytes(StringView(table[middle].code, TextCurrency::CodeBytes), code);
        if (order == 0) {
            return &table[middle];
        }

        if (order < 0) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return nullptr;
}

// 통화 앞뒤 글자를 붙인다: ¤는 symbol, -는 minus로 바꾸고 나머지는 그대로다.
void CultureRulesAppendAffix(String& out, StringView affix, StringView symbol,
                             StringView minus) noexcept {
    usize index = 0;
    while (index < affix.ByteCount()) {
        const StringView rest = affix.SliceBytes(index, affix.ByteCount() - index);
        if (rest.StartsWith(CultureRulesCurrencyMark)) {
            CultureRulesAppend(out, symbol);
            index += CultureRulesCurrencyMark.ByteCount();
            continue;
        }

        const StringView next = rest.SliceBytes(0, 1);
        if (next.Data()[0] == CultureRulesMinusMark) {
            CultureRulesAppend(out, minus);
            ++index;
            continue;
        }

        // 여러 byte 글자를 나누지 않게 다음 표지까지 한 번에 붙인다.
        usize end = 1;
        while (end < rest.ByteCount() && rest.Data()[end] != CultureRulesMinusMark &&
               !rest.SliceBytes(end, rest.ByteCount() - end).StartsWith(CultureRulesCurrencyMark)) {
            ++end;
        }

        CultureRulesAppend(out, rest.SliceBytes(0, end));
        index += end;
    }
}

// 비율에 100을 곱한 숫자다(소수 0자리). 정수는 넘치지 않으면 정수로 곱해 정확하다.
TextNumber CultureRulesPercent(const TextNumber& ratio) noexcept {
    TextNumber percent;
    if (ratio.kind == TextNumber::Kind::SignedInteger &&
        ratio.signedValue <= NumericLimits<int64>::Max() / CultureRulesPercentScale &&
        ratio.signedValue >= NumericLimits<int64>::Min() / CultureRulesPercentScale) {
        percent = TextNumber::Signed(ratio.signedValue * CultureRulesPercentScale);
    } else if (ratio.kind == TextNumber::Kind::UnsignedInteger &&
               ratio.unsignedValue <= NumericLimits<uint64>::Max() / CultureRulesPercentScale) {
        percent = TextNumber::Unsigned(ratio.unsignedValue * CultureRulesPercentScale);
    } else {
        double real = ratio.realValue;
        if (ratio.kind == TextNumber::Kind::SignedInteger) {
            real = static_cast<double>(ratio.signedValue);
        } else if (ratio.kind == TextNumber::Kind::UnsignedInteger) {
            real = static_cast<double>(ratio.unsignedValue);
        }

        percent = TextNumber::Real(real * static_cast<double>(CultureRulesPercentScale));
    }

    percent.maxFractionDigits = 0;
    return percent;
}

// 부모 사슬 단계 순서로 찾은 표 색인이다. 없으면 null이다.
const detail::cldr::LocaleIndex*
CultureRulesFindInChain(Span<const detail::cldr::LocaleIndex> table,
                        const CultureChain& chain) noexcept {
    for (usize step = 0; step < chain.count; ++step) {
        if (const detail::cldr::LocaleIndex* found =
                CultureRulesFindKey(table, chain.steps[step].View())) {
            return found;
        }
    }

    return nullptr;
}

// 복수 규칙 묶음 색인이다: 확장형(L-S-R-변이형)에서 끝 subtag를 하나씩 떼어 L-S까지 보고,
// 마지막으로 언어만의 비교형(languageForm — 문자 체계가 기본과 다른 hi-Latn도 hi 규칙)을 본다.
// 없으면 root(other만)다.
uint16 CultureRulesPluralIndex(Span<const detail::cldr::LocaleIndex> table,
                               const CultureTag& expanded,
                               const CultureTag& languageForm) noexcept {
    StringView key = expanded.View();
    const usize shortest = expanded.Language().ByteCount() + 1 + expanded.Script().ByteCount();
    while (true) {
        if (const detail::cldr::LocaleIndex* found = CultureRulesFindKey(table, key)) {
            return found->index;
        }

        if (key.ByteCount() <= shortest) {
            break;
        }

        usize cut = key.ByteCount();
        while (cut > 0 && key.Data()[cut - 1] != '-') {
            --cut;
        }

        key = StringView(key.Data(), cut - 1);
    }

    const detail::cldr::LocaleIndex* found = CultureRulesFindKey(table, languageForm.View());
    return found != nullptr ? found->index : CultureRulesRootIndex;
}

} // namespace

namespace {

// 비교형 키의 태그다. 문자 체계를 빼도 같은 비교형이면 뺀다(ko-Kore → ko, zh-Hant는 그대로). 키는
// 생성기가 만든 값이라 읽지 못하면 Fatal이다.
CultureTag CultureRulesShortTag(StringView key) noexcept {
    auto full = CultureTag::Parse(key);
    if (!full) {
        platform::Fatal("A CLDR number locale key is not a culture tag");
    }

    char text[MaxCultureTagBytes] = {};
    usize length = 0;
    const CultureTag& tag = full.Value();
    for (const StringView part : {tag.Language(), tag.Region(), tag.Variants()}) {
        if (part.IsEmpty()) {
            continue;
        }

        if (length != 0) {
            text[length++] = '-';
        }

        for (usize index = 0; index < part.ByteCount(); ++index) {
            text[length++] = part.Data()[index];
        }
    }

    auto shorter = CultureTag::Parse(StringView(text, length));
    if (!shorter) {
        return tag;
    }

    auto form = CultureMatchForm(shorter.Value());
    return form && form.Value() == tag ? shorter.Value() : tag;
}

// 대소문자 규칙이 따로 있는 언어다(5.10절 — ICU ucase_getCaseLocale과 같다).
CaseMappingLanguage CultureRulesCaseLanguage(StringView language) noexcept {
    if (language == "tr" || language == "az") {
        return CaseMappingLanguage::Turkic;
    }

    if (language == "lt") {
        return CaseMappingLanguage::Lithuanian;
    }

    if (language == "el") {
        return CaseMappingLanguage::Greek;
    }

    return language == "hy" ? CaseMappingLanguage::Armenian : CaseMappingLanguage::Root;
}

} // namespace

// 표기 profile과 culture의 기수·서수 묶음, 대소문자 규칙으로 된 규칙이다. 복수 규칙은 subtag 떼기로
// 찾는다(parentLocales 없음 — ICU PluralRules와 같다).
Result<CultureRules> CultureRules::WithPlurals(const CultureTag& culture,
                                               const Formats& formats) noexcept {
    auto expanded = ExpandCultureTag(culture);
    if (!expanded) {
        return Result<CultureRules>::Failure(expanded.Error());
    }

    auto language = CultureTag::Parse(culture.Language());
    if (!language) {
        return Result<CultureRules>::Failure(language.Error());
    }

    auto languageForm = CultureMatchForm(language.Value());
    if (!languageForm) {
        return Result<CultureRules>::Failure(languageForm.Error());
    }

    const uint16 cardinal = CultureRulesPluralIndex(detail::cldr::CardinalLocales, expanded.Value(),
                                                    languageForm.Value());
    const uint16 ordinal = CultureRulesPluralIndex(detail::cldr::OrdinalLocales, expanded.Value(),
                                                   languageForm.Value());
    return Result<CultureRules>::Success(
        CultureRules(formats, cardinal, ordinal, CultureRulesCaseLanguage(culture.Language())));
}

Result<CultureRules> CultureRules::Find(const CultureTag& culture) noexcept {
    if (culture.IsEmpty() || IsPseudoCulture(culture)) {
        return Result<CultureRules>::Failure(ErrorCode::InvalidArgument);
    }

    // 숫자·날짜·통화 profile은 부모 사슬(parentLocales 포함 — main 데이터 상속)로 찾는다.
    auto chain = BuildCultureChain(culture);
    if (!chain) {
        return Result<CultureRules>::Failure(chain.Error());
    }

    const detail::cldr::LocaleIndex* numbers =
        CultureRulesFindInChain(detail::cldr::NumberLocales, chain.Value());
    if (numbers == nullptr) {
        return Result<CultureRules>::Failure(ErrorCode::NotFound);
    }

    // 생성기가 세 표를 같은 locale로 만든다. 그래도 없으면 root 표기다.
    Formats formats;
    formats.numbers = numbers->index;
    if (const detail::cldr::LocaleIndex* dates =
            CultureRulesFindInChain(detail::cldr::DateLocales, chain.Value())) {
        formats.dates = dates->index;
    }

    if (const detail::cldr::LocaleIndex* currencies =
            CultureRulesFindInChain(detail::cldr::CurrencyLocales, chain.Value())) {
        formats.currencies = currencies->index;
    }

    return WithPlurals(culture, formats);
}

Result<CultureRules> CultureRules::FindWithRootNumbers(const CultureTag& culture) noexcept {
    if (culture.IsEmpty() || IsPseudoCulture(culture)) {
        return Result<CultureRules>::Failure(ErrorCode::InvalidArgument);
    }

    return WithPlurals(culture, Formats{});
}

Result<CultureRules> CultureRules::FindForText(const CultureTag& culture,
                                               bool& rootNumbers) noexcept {
    auto found = Find(culture);
    if (found) {
        rootNumbers = false;
        return found;
    }

    if (found.Error() == ErrorCode::NotFound) {
        auto plurals = FindWithRootNumbers(culture);
        if (plurals) {
            rootNumbers = true;
        }

        return plurals;
    }

    if (found.Error() == ErrorCode::Unsupported) {
        rootNumbers = true;
        return Result<CultureRules>::Success(Root());
    }

    return found;
}

CultureRules CultureRules::Root() noexcept {
    return CultureRules(Formats{}, CultureRulesRootIndex, CultureRulesRootIndex,
                        CaseMappingLanguage::Root);
}

Result<void> CultureRules::ListCultures(Array<CultureTag>& out) noexcept {
    out.Clear();
    if (auto reserved = out.TryReserve(detail::cldr::NumberLocalesCount); !reserved) {
        return reserved;
    }

    for (const detail::cldr::LocaleIndex& locale : detail::cldr::NumberLocales) {
        // 표의 키는 비교형(language-Script[-Region][-variant])이다.
        const CultureTag culture = CultureRulesShortTag(StringView(locale.key));
        if (auto pushed = out.TryPushBack(culture); !pushed) {
            out.Clear();
            return pushed;
        }
    }

    algo::Sort(out.View(), [](const CultureTag& left, const CultureTag& right) noexcept {
        return StringView::CompareBytes(left.View(), right.View()) < 0;
    });
    return Result<void>::Success();
}

CultureRules CultureRules::WithFormatsOf(const CultureRules& formats) const noexcept {
    return CultureRules(formats.formats_, cardinal_, ordinal_, casing_);
}

Result<void> CultureRules::TryToUpper(StringView text, String& out) const noexcept {
    StringBuilder<256> shown(out.GetAllocator());
    if (auto mapped = rocks::TryToUpper(text, casing_, shown); !mapped) {
        return mapped;
    }

    return out.TryAppend(shown.View());
}

Result<void> CultureRules::TryToLower(StringView text, String& out) const noexcept {
    StringBuilder<256> shown(out.GetAllocator());
    if (auto mapped = rocks::TryToLower(text, casing_, shown); !mapped) {
        return mapped;
    }

    return out.TryAppend(shown.View());
}

PluralCategory CultureRules::Cardinal(const TextNumber& value) const noexcept {
    CultureRulesDigits parts;
    CultureRulesSplit(value, parts);
    if (!parts.finite) {
        return PluralCategory::Other;
    }

    return detail::cldr::CardinalRuleSets[cardinal_].rule(CultureRulesOperands(parts));
}

PluralCategory CultureRules::Ordinal(const TextNumber& value) const noexcept {
    CultureRulesDigits parts;
    CultureRulesSplit(value, parts);
    if (!parts.finite) {
        return PluralCategory::Other;
    }

    return detail::cldr::OrdinalRuleSets[ordinal_].rule(CultureRulesOperands(parts));
}

void CultureRules::FormatNumber(const TextNumber& value, bool grouping,
                                String& out) const noexcept {
    const detail::cldr::NumberProfile& profile = detail::cldr::NumberProfiles[formats_.numbers];
    CultureRulesDigits parts;
    CultureRulesSplit(value, parts);
    if (parts.negative) {
        CultureRulesAppend(out, StringView(profile.minus));
    }

    CultureRulesAppendMagnitude(
        out, parts, profile,
        grouping ? CultureRulesGrouping{profile.primaryGrouping, profile.secondaryGrouping}
                 : CultureRulesGrouping{});
}

void CultureRules::FormatPercent(const TextNumber& ratio, String& out) const noexcept {
    const detail::cldr::NumberProfile& profile = detail::cldr::NumberProfiles[formats_.numbers];
    CultureRulesDigits parts;
    CultureRulesSplit(CultureRulesPercent(ratio), parts);
    if (parts.negative) {
        CultureRulesAppend(out, StringView(profile.minus));
    }

    CultureRulesAppend(out, StringView(profile.percentPrefix));
    CultureRulesAppendMagnitude(
        out, parts, profile,
        CultureRulesGrouping{profile.percentPrimaryGrouping, profile.percentSecondaryGrouping});
    CultureRulesAppend(out, StringView(profile.percentSuffix));
}

void CultureRules::FormatCurrency(const TextCurrency& amount, String& out) const noexcept {
    const StringView code = amount.Code();
    const detail::cldr::CurrencyProfile& profile =
        detail::cldr::CurrencyProfiles[formats_.currencies];
    const detail::cldr::CurrencyEntry* entry = CultureRulesFindCurrency(
        Span<const detail::cldr::CurrencyEntry>(detail::cldr::CurrencyEntries + profile.entryBegin,
                                                profile.entryCount),
        code);
    // 표에 없는 통화는 코드가 기호이고(글자라 숫자와 띄운다) 이 언어의 표기를 쓴다.
    StringView symbol = code;
    bool spaceAfter = true;
    bool spaceBefore = true;
    uint16 formatIndex = profile.format;
    if (entry != nullptr) {
        const detail::cldr::CurrencySymbolText& shown =
            detail::cldr::CurrencySymbolTexts[entry->text];
        symbol = StringView(shown.text);
        spaceAfter = shown.spaceAfter;
        spaceBefore = shown.spaceBefore;
        formatIndex = entry->format;
    }

    const detail::cldr::CurrencyFormat& format = detail::cldr::CurrencyFormats[formatIndex];
    uint8 digits = detail::cldr::DefaultCurrencyDigits;
    if (const detail::cldr::CurrencyDigits* own = CultureRulesFindCurrency(
            Span<const detail::cldr::CurrencyDigits>(detail::cldr::CurrencyDigitsTable), code)) {
        digits = own->digits;
    }

    CultureRulesDigits parts;
    if (amount.IsMinorUnits()) {
        CultureRulesSplitUnits(amount.MinorUnits(), amount.UnitDigits(), digits, parts);
    } else {
        TextNumber number = TextNumber::Real(amount.Amount());
        number.minFractionDigits = digits;
        number.maxFractionDigits = digits;
        CultureRulesSplit(number, parts);
    }

    detail::cldr::NumberProfile numbers = detail::cldr::NumberProfiles[formats_.numbers];
    numbers.decimal = format.decimal;
    numbers.group = format.group;
    const StringView minus(numbers.minus);
    const StringView prefix(parts.negative ? format.negativePrefix : format.prefix);
    const StringView suffix(parts.negative ? format.negativeSuffix : format.suffix);
    CultureRulesAppendAffix(out, prefix, symbol, minus);
    if (spaceAfter && prefix.EndsWith(CultureRulesCurrencyMark)) {
        CultureRulesAppend(out, CultureRulesCurrencySpace);
    }

    CultureRulesAppendMagnitude(
        out, parts, numbers,
        CultureRulesGrouping{format.primaryGrouping, format.secondaryGrouping});
    if (spaceBefore && suffix.StartsWith(CultureRulesCurrencyMark)) {
        CultureRulesAppend(out, CultureRulesCurrencySpace);
    }

    CultureRulesAppendAffix(out, suffix, symbol, minus);
}

void CultureRules::FormatDuration(TimeSpan span, String& out) const noexcept {
    const detail::cldr::NumberProfile& profile = detail::cldr::NumberProfiles[formats_.numbers];
    const int64 total = span.Ticks() / TimeSpan::TicksPerSecond;
    if (total < 0) {
        CultureRulesAppend(out, StringView(profile.minus));
    }

    const uint64 seconds = static_cast<uint64>(total < 0 ? -total : total);
    const uint64 hours = seconds / CultureRulesSecondsPerHour;
    const uint64 minutes = seconds % CultureRulesSecondsPerHour / CultureRulesSecondsPerMinute;
    // 맨 앞 칸 뒤의 칸은 구분자와 두 자리다.
    auto appendPart = [&](uint64 value) noexcept {
        const char digits[] = {static_cast<char>('0' + value / CultureRulesDecimalBase),
                               static_cast<char>('0' + value % CultureRulesDecimalBase)};
        CultureRulesAppend(out, StringView(profile.timeSeparator));
        CultureRulesAppendDigits(out, StringView(digits, sizeof(digits)), profile,
                                 CultureRulesGrouping{});
    };
    FormatNumber(TextNumber::Unsigned(hours != 0 ? hours : minutes), true, out);
    if (hours != 0) {
        appendPart(minutes);
    }

    appendPart(seconds % CultureRulesSecondsPerMinute);
}

Span<const PluralCategory> CultureRules::CardinalCategories() const noexcept {
    const detail::cldr::PluralRuleSet& set = detail::cldr::CardinalRuleSets[cardinal_];
    return Span<const PluralCategory>(set.categories, set.categoryCount);
}

Span<const PluralCategory> CultureRules::OrdinalCategories() const noexcept {
    const detail::cldr::PluralRuleSet& set = detail::cldr::OrdinalRuleSets[ordinal_];
    return Span<const PluralCategory>(set.categories, set.categoryCount);
}

} // namespace rocks

namespace rocks::detail {

bool ShownTextNumberInteger(const TextNumber& value, uint64& integer) noexcept {
    CultureRulesDigits parts;
    CultureRulesSplit(value, parts);
    if (!parts.finite || (parts.negative && parts.integer != StringView("0"))) {
        return false;
    }

    for (usize index = 0; index < parts.fraction.ByteCount(); ++index) {
        if (parts.fraction.Data()[index] != '0') {
            return false;
        }
    }

    uint64 whole = 0;
    for (usize index = 0; index < parts.integer.ByteCount(); ++index) {
        const uint64 digit = static_cast<uint64>(parts.integer.Data()[index] - '0');
        if (whole > (NumericLimits<uint64>::Max() - digit) / CultureRulesDecimalBase) {
            return false;
        }

        whole = whole * CultureRulesDecimalBase + digit;
    }

    integer = whole;
    return true;
}

// 보이는 소수 자리가 있으면 끝 소수 숫자 하나(소수는 한 자리씩 읽는다), 정수면 정수 읽기다. 부호는
// 보지 않고, NaN·무한대는 Other다(5.4절 "LZ4c 구현 규칙").
TextJosaSound TextJosaSoundOfNumber(const TextNumber& value) noexcept {
    CultureRulesDigits parts;
    CultureRulesSplit(value, parts);
    if (!parts.finite) {
        return TextJosaSound::Other;
    }

    if (!parts.fraction.IsEmpty()) {
        const char last = parts.fraction.Data()[parts.fraction.ByteCount() - 1];
        return TextJosaSoundOfDigit(static_cast<uint8>(last - '0'));
    }

    const StringView integer = parts.integer;
    usize zeros = 0;
    for (usize end = integer.ByteCount(); end != 0; --end) {
        const char digit = integer.Data()[end - 1];
        if (digit != '0') {
            return TextJosaSoundOfInteger(static_cast<uint8>(digit - '0'), zeros);
        }

        ++zeros;
    }

    return TextJosaSoundOfInteger(TextJosaNoDigit, zeros);
}

} // namespace rocks::detail
