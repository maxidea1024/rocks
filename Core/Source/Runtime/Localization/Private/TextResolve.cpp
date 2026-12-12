#include "LocalizationInternal.h"
#include <Core/Algorithms.h>
#include <Core/Text/StringBuilder.h>

// 문구 해석이다(Docs/Design/Localization 5.2·5.6절). Localized(코드·에셋 문구)와 번역은 서식
// 문법(TextPattern.h)으로 읽고, Invariant·Integer는 글자 그대로다. Format은 pattern을 서식으로 읽어
// 인자를 넣는다. 숫자·복수형은 임시 영어 규칙이다(5.5절 — LZ4가 언어별 CLDR 표로 바꾼다).
namespace rocks::detail {

namespace {

// 복수 범주의 selector 이름이다(PluralCategory 순서 — 5.5절).
enum class PluralCategory : uint8 {
    Zero,
    One,
    Two,
    Few,
    Many,
    Other
};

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

// 숫자 표기의 버퍼 크기다(double의 가장 큰 고정 소수점 표기 309자리 + 소수 3자리 + 부호·점).
constexpr usize NumberTextBytes = 400;

// 숫자를 표기 직전의 조각으로 나눈 것이다(정수부 숫자열, 소수부 숫자열, 부호). 복수 범주와 =N
// 비교가 표시되는 값(CLDR 피연산자 i·v)으로 고르도록 같은 조각을 쓴다.
struct NumberParts {
    char storage[NumberTextBytes];
    StringView integer;  // 부호 없는 정수부 숫자
    StringView fraction; // 끝 0을 뗀 소수부 숫자(없으면 비어 있음)
    bool negative = false;
    bool finite = true;
    bool nan = false;
};

void SplitNumber(const TextNode& number, NumberParts& parts) noexcept {
    FixedStringBuilder text{Span<char>(parts.storage)};
    bool formatted = true;
    if (number.numberKind == TextNumberKind::Signed) {
        formatted = static_cast<bool>(text.TryAppendFormat("{}", number.signedValue));
    } else if (number.numberKind == TextNumberKind::Unsigned) {
        formatted = static_cast<bool>(text.TryAppendFormat("{}", number.unsignedValue));
    } else {
        const double value = number.realValue;
        if (value != value) {
            parts.finite = false;
            parts.nan = true;
            return;
        }

        if (value > 1.7976931348623157e308 || value < -1.7976931348623157e308) {
            parts.finite = false;
            parts.negative = value < 0;
            return;
        }

        // 소수 자리는 최소 0·최대 3이다(5.5절 TextNumber 기본 — 끝 0은 아래에서 뗀다).
        formatted = static_cast<bool>(text.TryAppendFormat("{:.3f}", value));
    }

    if (!formatted) {
        platform::Fatal("Text number argument could not be formatted");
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
    if (point < view.ByteCount()) {
        usize end = view.ByteCount();
        while (end > point + 1 && view.Data()[end - 1] == '0') {
            --end;
        }

        parts.fraction = StringView(view.Data() + point + 1, end - point - 1);
    }

    // 반올림으로 0이 된 음수(-0.0001 → -0)는 부호를 떼지 않는다(CLDR 표기와 같다).
}

// 정수부 끝 두 자리의 값이다(서수 규칙 n % 10·n % 100).
uint32 LastTwoDigits(StringView integer) noexcept {
    const usize count = integer.ByteCount();
    const uint32 ones = count >= 1 ? static_cast<uint32>(integer.Data()[count - 1] - '0') : 0;
    const uint32 tens = count >= 2 ? static_cast<uint32>(integer.Data()[count - 2] - '0') : 0;
    return tens * 10 + ones;
}

// 영어 기수 규칙(임시): one = 정수 1(소수 자리가 보이지 않을 때 — i = 1, v = 0).
PluralCategory EnglishCardinal(const NumberParts& parts) noexcept {
    return parts.finite && parts.fraction.IsEmpty() && parts.integer == StringView("1")
               ? PluralCategory::One
               : PluralCategory::Other;
}

// 영어 서수 규칙(임시): one(n%10=1, n%100≠11)·two(2, 12)·few(3, 13)·other.
PluralCategory EnglishOrdinal(const NumberParts& parts) noexcept {
    if (!parts.finite || !parts.fraction.IsEmpty()) {
        return PluralCategory::Other;
    }

    const uint32 lastTwo = LastTwoDigits(parts.integer);
    const uint32 last = lastTwo % 10;
    if (last == 1 && lastTwo != 11) {
        return PluralCategory::One;
    }

    if (last == 2 && lastTwo != 12) {
        return PluralCategory::Two;
    }

    if (last == 3 && lastTwo != 13) {
        return PluralCategory::Few;
    }

    return PluralCategory::Other;
}

// =N과 비교할 표시 값이다. 표시되는 값이 음이 아닌 정수(-0 포함)이고 uint64에 들면 참이다.
bool ExactValue(const NumberParts& parts, uint64& value) noexcept {
    if (!parts.finite || !parts.fraction.IsEmpty() ||
        (parts.negative && parts.integer != StringView("0"))) {
        return false;
    }

    value = 0;
    for (usize index = 0; index < parts.integer.ByteCount(); ++index) {
        const uint64 digit = static_cast<uint64>(parts.integer.Data()[index] - '0');
        if (value > (NumericLimits<uint64>::Max() - digit) / 10) {
            return false;
        }

        value = value * 10 + digit;
    }

    return true;
}

} // namespace

class TextResolver {
public:
    static Result<ResolvedText> Run(const Text& text, const TextContextSnapshot& context,
                                    TextResolveLimits limits) noexcept {
        if (!text.node_ || !context.data_ || limits.maxDepth > 64) {
            return Result<ResolvedText>::Failure(ErrorCode::InvalidArgument);
        }
        ResolvedText result;
        TextResolver resolver(CurrentTextAllocator(), *context.data_, limits, result.diagnostics);
        auto resolved = resolver.Visit(text.node_, result.value, 1);
        if (!resolved) {
            return Result<ResolvedText>::Failure(resolved.Error());
        }
        return Result<ResolvedText>::Success(Move(result));
    }

private:
    // pattern 하나를 내는 처리기다(TextPatternParser 출력 모드).
    class PatternRenderer {
    public:
        PatternRenderer(TextResolver& resolver, const TextNode* format, String& output,
                        uint32 depth) noexcept
            : resolver_(resolver), format_(format), output_(output), depth_(depth) {
        }

        ErrorCode Error() const noexcept {
            return error_;
        }

        TextPatternError OnArgument(StringView, TextArgumentUse) noexcept {
            return TextPatternError::None;
        }

        bool OnLiteral(StringView bytes) noexcept {
            return Keep(resolver_.Append(output_, bytes));
        }

        bool OnValue(StringView name, TextPatternValueStyle style, usize josaPair,
                     StringView raw) noexcept {
            auto argument = Find(name);
            if (!argument) {
                return false;
            }

            if (!argument.Value()) {
                return Missing(raw);
            }

            const TextNode& value = *argument.Value();
            if (style == TextPatternValueStyle::Josa) {
                return Josa(josaPair);
            }

            if (value.kind == TextKind::Number) {
                return Keep(resolver_.AppendNumber(
                    value, style != TextPatternValueStyle::NumberUngrouped, output_));
            }

            // 삽입 인자의 결과는 다시 파싱하지 않는다(그 Text를 따로 푼 결과를 그대로 붙인다).
            return Keep(resolver_.Visit(&value, output_, depth_ + 1));
        }

        bool OnChoiceTarget(StringView name, TextPatternChoice kind, StringView raw,
                            TextPatternChoiceTarget& target) noexcept {
            auto argument = Find(name);
            if (!argument) {
                return false;
            }

            if (!argument.Value()) {
                target.render = false;
                return Missing(raw);
            }

            const TextNode& value = *argument.Value();
            target.keyword = "other";
            if (kind == TextPatternChoice::Select) {
                // 인자 Text를 지금 언어로 푼 문자열이 selector다(숫자 값은 other).
                if (value.kind != TextKind::Number) {
                    selected_.Clear();
                    if (!Keep(resolver_.Visit(&value, selected_, depth_ + 1))) {
                        return false;
                    }

                    target.keyword = selected_.View();
                }

                return true;
            }

            // 숫자가 아닌 값(번역이 원문과 다른 자리에 쓴 Text 인자)은 other로 고른다.
            if (value.kind != TextKind::Number) {
                return true;
            }

            NumberParts parts;
            SplitNumber(value, parts);
            target.keyword = PluralCategoryName(
                kind == TextPatternChoice::Plural ? EnglishCardinal(parts) : EnglishOrdinal(parts));
            target.exactComparable = ExactValue(parts, target.exactValue);
            return true;
        }

        bool OnPluralNumber(StringView name) noexcept {
            auto argument = Find(name);
            if (!argument) {
                return false;
            }

            const TextNode* value = argument.Value();
            if (!value || value->kind != TextKind::Number) {
                return Keep(resolver_.Append(output_, "#"));
            }

            return Keep(resolver_.AppendNumber(*value, true, output_));
        }

    private:
        bool Keep(Result<void> result) noexcept {
            if (!result) {
                error_ = result.Error();
                return false;
            }

            return true;
        }

        // 인자를 찾는다. 없으면 nullptr(성공 — 그 자리를 원문대로 둔다)이고, 실패는 한도 초과다.
        Result<const TextNode*> Find(StringView name) noexcept {
            if (!format_) {
                return Result<const TextNode*>::Success(nullptr);
            }

            auto found = resolver_.FindArgument(*format_, name);
            if (!found) {
                error_ = found.Error();
            }

            return found;
        }

        bool Missing(StringView raw) noexcept {
            if (resolver_.diagnostics_.missingArguments == NumericLimits<uint64>::Max()) {
                error_ = ErrorCode::Overflow;
                return false;
            }

            ++resolver_.diagnostics_.missingArguments;
            return Keep(resolver_.Append(output_, raw));
        }

        // 조사는 두 형태를 함께 쓴다(5.4절의 "그 밖" 표기 — 받침 판정은 LZ4). 뒤 형태가 앞 형태의
        // 끝이면 (앞 머리)뒤 꼴(예: (으)로), 아니면 앞(뒤) 꼴(예: 을(를))이다.
        bool Josa(usize pair) noexcept {
            const TextJosaPair& forms = TextJosaPairs[pair];
            const StringView consonant = forms.consonant;
            const StringView vowel = forms.vowel;
            const usize head = consonant.ByteCount() - vowel.ByteCount();
            const bool suffix = consonant.ByteCount() > vowel.ByteCount() &&
                                StringView(consonant.Data() + head, vowel.ByteCount()) == vowel;
            if (suffix) {
                return Keep(resolver_.Append(output_, "(")) &&
                       Keep(resolver_.Append(output_, StringView(consonant.Data(), head))) &&
                       Keep(resolver_.Append(output_, ")")) &&
                       Keep(resolver_.Append(output_, vowel));
            }

            return Keep(resolver_.Append(output_, consonant)) &&
                   Keep(resolver_.Append(output_, "(")) && Keep(resolver_.Append(output_, vowel)) &&
                   Keep(resolver_.Append(output_, ")"));
        }

        TextResolver& resolver_;
        const TextNode* format_;
        String& output_;
        uint32 depth_;
        // select 값을 푼 문자열이다(고를 동안만 쓴다 — 고른 뒤 안쪽 select가 다시 쓴다).
        String selected_{resolver_.allocator_};
        ErrorCode error_ = ErrorCode::CapacityExceeded;
    };

    TextResolver(Allocator& allocator, const TextContextData& context, TextResolveLimits limits,
                 TextResolveDiagnostics& diagnostics) noexcept
        : allocator_(allocator), context_(context), limits_(limits), remaining_(limits.maxWork),
          diagnostics_(diagnostics) {
    }

    // 뺄셈 방식으로 budget을 소비해 검사 전에 누적 계수가 wrap하지 않는다.
    bool Spend(uint64 count) noexcept {
        if (count > remaining_) {
            return false;
        }
        remaining_ -= count;
        return true;
    }

    Result<void> Append(String& output, StringView text) noexcept {
        if (output.ByteCount() > limits_.maxOutputBytes ||
            text.ByteCount() > limits_.maxOutputBytes - output.ByteCount() ||
            !Spend(text.ByteCount())) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }
        return output.TryAppend(text);
    }

    // 숫자를 임시 영어 표기로 붙인다: 정수부 3자리마다 ,(grouping일 때), 소수점 ., 실수는 소수
    // 3자리까지(끝 0은 뗀다), NaN·∞.
    Result<void> AppendNumber(const TextNode& number, bool grouping, String& output) noexcept {
        NumberParts parts;
        SplitNumber(number, parts);
        if (!parts.finite) {
            if (parts.nan) {
                return Append(output, "NaN");
            }

            // U+221E INFINITY.
            return Append(output, parts.negative ? StringView("-\xE2\x88\x9E")
                                                 : StringView("\xE2\x88\x9E"));
        }

        char storage[NumberTextBytes + NumberTextBytes / 3 + 4];
        usize length = 0;
        if (parts.negative) {
            storage[length++] = '-';
        }

        const usize digits = parts.integer.ByteCount();
        for (usize index = 0; index < digits; ++index) {
            if (grouping && index != 0 && (digits - index) % 3 == 0) {
                storage[length++] = ',';
            }

            storage[length++] = parts.integer.Data()[index];
        }

        if (!parts.fraction.IsEmpty()) {
            storage[length++] = '.';
            for (usize index = 0; index < parts.fraction.ByteCount(); ++index) {
                storage[length++] = parts.fraction.Data()[index];
            }
        }

        return Append(output, StringView(storage, length));
    }

    // 사슬 앞에서부터 보며 revision이 맞는 첫 번역을 고른다(Docs/Design/Localization 8.2절 — 앞
    // 단계의 낡은 번역이 뒤 단계의 맞는 번역을 가리지 않는다). 빈 사슬(원문 언어)은 세지 않는다.
    // 단계마다 이진 탐색 한 번이 작업량 1이다(빈 catalog는 찾지 않아 0 — 7.6절).
    Result<StringView> Translate(const TextNode& node, bool& translated) noexcept {
        translated = false;
        if (context_.count == 0) {
            return Result<StringView>::Success(node.source.View());
        }

        bool stale = false;
        for (usize step = 0; step < context_.count; ++step) {
            const CatalogData& catalog = *context_.chain[step].data_;
            if (catalog.ids.IsEmpty()) {
                continue;
            }

            if (!Spend(1)) {
                return Result<StringView>::Failure(ErrorCode::CapacityExceeded);
            }

            // 한 catalog 안에서 TextId는 하나다(Create가 정렬하고 중복을 거부한다).
            const usize index = algo::BinarySearch(catalog.ids.View(), node.id, GuidLess);
            if (index == algo::NotFound) {
                continue;
            }

            const CatalogSlot& slot = catalog.slots[index];
            if (slot.sourceRevision == node.sourceRevision) {
                translated = true;
                return Result<StringView>::Success(
                    catalog.translations.View().SliceBytes(slot.offset, slot.length));
            }

            stale = true;
        }

        uint64& counter = stale ? diagnostics_.staleTranslations : diagnostics_.missingTranslations;
        if (counter == NumericLimits<uint64>::Max()) {
            return Result<StringView>::Failure(ErrorCode::Overflow);
        }

        ++counter;
        if (context_.observer) {
            TextTranslationMiss miss;
            miss.id = node.id;
            miss.key = node.key.View();
            miss.stale = stale;
            context_.observer->OnTranslationMissing(miss);
        }

        return Result<StringView>::Success(node.source.View());
    }

    // text를 서식으로 읽어 output에 낸다. 문법 오류면 false이고 아무것도 내지 않았다(출력 전에
    // 검사한다). 한도 초과 등은 그 오류다(부분 출력은 해석 전체가 실패하므로 쓰이지 않는다).
    Result<bool> RenderPattern(StringView text, const TextNode* format, String& output,
                               uint32 depth) noexcept {
        // 서식 읽기에 work를 부과한다: 검사 한 번과 출력 한 번. 고른 case는 중첩 깊이만큼 더 읽힐
        // 수 있으나 MaxTextFormatDepth로 묶인 상수 배다.
        if (text.ByteCount() > remaining_ / 2 || !Spend(text.ByteCount() * 2)) {
            return Result<bool>::Failure(ErrorCode::CapacityExceeded);
        }

        PatternRenderer renderer(*this, format, output, depth);
        const TextPatternFailure failure = RenderTextPattern(text, renderer);
        if (failure.error == TextPatternError::Stopped) {
            return Result<bool>::Failure(renderer.Error());
        }

        return Result<bool>::Success(!failure.Failed());
    }

    // 서식 문구 하나(번역 또는 원문)를 output에 붙인다. 번역의 문법이 틀리면 원문으로, 원문도
    // 틀리면(데이터 pattern) 원문 글자 그대로다. 문법은 출력 전에 보므로 틀린 번역이 남긴
    // 출력·진단은 없다.
    Result<void> AppendPattern(const TextNode& source, const TextNode* format, String& output,
                               uint32 depth) noexcept {
        bool translated = false;
        StringView text = source.source.View();
        if (source.kind == TextKind::Localized) {
            auto translation = Translate(source, translated);
            if (!translation) {
                return Result<void>::Failure(translation.Error());
            }

            text = translation.Value();
        }

        auto rendered = RenderPattern(text, format, output, depth);
        if (!rendered) {
            return Result<void>::Failure(rendered.Error());
        }

        if (!rendered.Value() && translated) {
            if (diagnostics_.invalidTranslations == NumericLimits<uint64>::Max()) {
                return Result<void>::Failure(ErrorCode::Overflow);
            }

            ++diagnostics_.invalidTranslations;
            rendered = RenderPattern(source.source.View(), format, output, depth);
            if (!rendered) {
                return Result<void>::Failure(rendered.Error());
            }
        }

        if (!rendered.Value()) {
            return Append(output, source.source.View());
        }

        return Result<void>::Success();
    }

    Result<void> Visit(const TextNode* node, String& output, uint32 depth) noexcept {
        if (depth > limits_.maxDepth || !Spend(1)) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        switch (node->kind) {
        case TextKind::Format:
            // pattern과 인자는 Format 노드 아래 한 단계다(인자 Visit은 depth + 1).
            if (depth + 1 > limits_.maxDepth || !Spend(1)) {
                return Result<void>::Failure(ErrorCode::CapacityExceeded);
            }

            return AppendPattern(*node->pattern, node, output, depth);
        case TextKind::Number:
            return AppendNumber(*node, true, output);
        case TextKind::Localized:
            if (node->patternSyntax) {
                return AppendPattern(*node, nullptr, output, depth);
            }

            break;
        case TextKind::Invariant:
        case TextKind::Integer:
            break;
        }

        // 글자 그대로다. String append의 UTF 검사와 출력 복사에 대해 각각 byte 단위 work를
        // 부과한다.
        const StringView source = node->source.View();
        if (!Spend(source.ByteCount())) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }
        return Append(output, source);
    }

    // 인자를 찾는다. 없으면 nullptr이다.
    Result<const TextNode*> FindArgument(const TextNode& node, StringView name) noexcept {
        for (usize index = 0; index < node.arguments.Size(); ++index) {
            if (!Spend(1)) {
                return Result<const TextNode*>::Failure(ErrorCode::CapacityExceeded);
            }
            const StringView candidate = node.arguments[index].name.View();
            if (candidate.ByteCount() != name.ByteCount()) {
                continue;
            }
            if (!Spend(name.ByteCount())) {
                return Result<const TextNode*>::Failure(ErrorCode::CapacityExceeded);
            }
            if (candidate == name) {
                return Result<const TextNode*>::Success(node.arguments[index].value);
            }
        }
        return Result<const TextNode*>::Success(nullptr);
    }

    Allocator& allocator_;
    const TextContextData& context_;
    TextResolveLimits limits_;
    uint64 remaining_;
    TextResolveDiagnostics& diagnostics_;
};

} // namespace rocks::detail

namespace rocks {

ResolvedText::ResolvedText() noexcept : value(detail::CurrentTextAllocator()) {
}

Result<ResolvedText> ResolveText(const Text& text, const TextContextSnapshot& context,
                                 TextResolveLimits limits) noexcept {
    return detail::TextResolver::Run(text, context, limits);
}

} // namespace rocks
