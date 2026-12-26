#include "LocalizationInternal.h"
#include "PseudoText.h"
#include <Base/NumericLimits.h>
#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Time/DateTime.h>
#include <Core/Time/TimeSpan.h>
#include <Localization/CultureRules.h>
#include <Localization/LocalizationLog.h>
#include <Platform/Atomics.h>

// 문구 해석이다(Docs/Design/Localization 5.2·5.6절). Localized(코드·에셋 문구)와 번역은 서식
// 문법(TextPattern.h)으로 읽고, Invariant·Integer는 글자 그대로다. Format은 pattern을 서식으로 읽어
// 인자를 넣는다. 숫자 표기·복수형은 문맥의 CultureRules다(5.6절 "LZ4b 구현 규칙").
namespace rocks::detail {

namespace {

// 숫자 인자 노드의 서식 숫자다(소수 자리는 TextNumber 기본 — 실수 최소 0·최대 3).
TextNumber ResolveTextNumber(const TextNode& number) noexcept {
    if (number.numberKind == TextNumberKind::Signed) {
        return TextNumber::Signed(number.signedValue);
    }

    if (number.numberKind == TextNumberKind::Unsigned) {
        return TextNumber::Unsigned(number.unsignedValue);
    }

    return TextNumber::Real(number.realValue);
}

// 지역 시각으로 바꾸지 못한 것을 이미 알렸는지다(프로세스에서 한 번만 알린다).
constinit platform::Atomic<uint32> localTimeFailureReported{0};

// 보일 시각이다.
struct ShownTime {
    // 벽시계 값이다. 지역 시각으로 바꾸지 못했으면 UTC 그대로다.
    DateTime wall;
    // wall에서 UTC를 뺀 값이다(시간대 표시 — 5.9절). TextWallClock은 0이고 쓰지 않는다.
    TimeSpan utcOffset;
    // 시간대가 없는 값(TextWallClock)인지다.
    bool wallClock = false;
    // 지역 시각으로 바꾸지 못해 UTC로 보이는지다. 시간대가 없는 시각 표기 뒤에 " UTC"를 붙인다.
    bool shownInUtc = false;
};

// 날짜·시각 인자가 보일 시각이다(5.7절). UTC 인자를 지역 시각으로 바꾸지 못하면 한 번 알리고 UTC로
// 보인다.
ShownTime ResolveShownTime(const TextNode& node) noexcept {
    auto time = DateTime::TryFromTicks(node.signedValue);
    if (!time) {
        platform::Fatal("A Text time argument is out of the DateTime range");
    }

    ShownTime shown;
    shown.wall = time.Value();
    shown.wallClock = node.wallClock;
    if (node.wallClock) {
        return shown;
    }

    if (auto local = time.Value().TryToLocal(); local) {
        shown.wall = local.Value();
        shown.utcOffset = TimeSpan::FromTicks(local.Value().Ticks() - node.signedValue);
        return shown;
    } else if (localTimeFailureReported.Exchange<platform::MemoryOrder::Relaxed>(1) == 0) {
        Log::Warning(LogLocalization,
                     "A time in a text could not be converted to local time ({Error}); it is shown "
                     "in UTC. Later failures are not reported",
                     ErrorCodeName(local.Error()));
    }

    shown.shownInUtc = true;
    return shown;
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
                        uint32 depth, PseudoTextWriter* pseudo) noexcept
            : resolver_(resolver), format_(format), output_(output), depth_(depth),
              pseudo_(pseudo) {
        }

        ErrorCode Error() const noexcept {
            return error_;
        }

        TextPatternError OnArgument(StringView, TextArgumentUse) noexcept {
            return TextPatternError::None;
        }

        // pseudo 문구면 글자 조각만 바꾼다(인자 값·숫자·#·조사는 바꾸지 않는다 — 8.5절).
        bool OnLiteral(StringView bytes) noexcept {
            if (pseudo_ != nullptr) {
                return Keep(pseudo_->Transform(
                    bytes, [this](StringView piece) { return resolver_.Append(output_, piece); }));
            }

            return Keep(resolver_.Append(output_, bytes));
        }

        bool OnValue(StringView name, TextPatternValueStyle style, usize detail,
                     StringView raw) noexcept {
            auto argument = Find(name);
            if (!argument) {
                return false;
            }

            if (!argument.Value()) {
                return Inserted(Missing(raw));
            }

            const TextNode& value = *argument.Value();
            if (style == TextPatternValueStyle::Josa) {
                TextJosaSound sound = TextJosaSound::Other;
                if (!Sound(value, sound)) {
                    return false;
                }

                return Inserted(Josa(detail, sound));
            }

            if (value.kind == TextKind::Number) {
                // 백분율은 "퍼센트"로 읽혀 받침이 없다. 숫자 표기 뒤의 josa는 숫자를 읽는다.
                if (style == TextPatternValueStyle::Percent) {
                    Remember(TextJosaSound::Vowel);
                    return Inserted(Keep(resolver_.AppendPercent(value, output_)));
                }

                Forget();
                return Inserted(Keep(resolver_.AppendNumber(
                    value, style != TextPatternValueStyle::NumberUngrouped, output_)));
            }

            if (value.kind == TextKind::DateTime || value.kind == TextKind::Duration ||
                value.kind == TextKind::Currency) {
                const usize shown = output_.ByteCount();
                if (!Keep(resolver_.AppendMeasure(value, style, detail, output_))) {
                    return false;
                }

                Remember(TextJosaSoundOfText(
                    output_.View().SliceBytes(shown, output_.ByteCount() - shown)));
                return Inserted(true);
            }

            // 삽입 인자의 결과는 다시 파싱하지 않는다(그 Text를 따로 푼 결과를 그대로 붙인다). 넣은
            // 결과의 끝소리를 기억해 같은 인자의 josa가 다시 풀지 않게 한다(5.4절 "LZ4c 구현
            // 규칙").
            const usize start = output_.ByteCount();
            if (!Keep(resolver_.Visit(&value, output_, depth_ + 1))) {
                return false;
            }

            Remember(
                TextJosaSoundOfText(output_.View().SliceBytes(start, output_.ByteCount() - start)));
            return Inserted(true);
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
                // 인자 Text를 지금 언어로 푼 문자열이 selector다(숫자 값은 other). pseudo는
                // selector를 바꾸지 않는다(바꾸면 case가 맞지 않는다 — 8.5절).
                if (value.kind != TextKind::Number) {
                    selected_.Clear();
                    const bool pseudo = resolver_.pseudo_;
                    resolver_.pseudo_ = false;
                    const bool visited = Keep(resolver_.Visit(&value, selected_, depth_ + 1));
                    resolver_.pseudo_ = pseudo;
                    if (!visited) {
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

            // 범주와 =N은 보이는 값(FormatNumber와 같은 반올림)으로 고른다. =N은 언어와 무관하다.
            const TextNumber number = ResolveTextNumber(value);
            const CultureRules& rules = resolver_.rules_;
            target.keyword = PluralCategoryName(
                kind == TextPatternChoice::Plural ? rules.Cardinal(number) : rules.Ordinal(number));
            target.exactComparable = ShownTextNumberInteger(number, target.exactValue);
            return true;
        }

        bool OnPluralNumber(StringView name) noexcept {
            auto argument = Find(name);
            if (!argument) {
                return false;
            }

            const TextNode* value = argument.Value();
            if (!value || value->kind != TextKind::Number) {
                return Inserted(Keep(resolver_.Append(output_, "#")));
            }

            Forget();
            return Inserted(Keep(resolver_.AppendNumber(*value, true, output_)));
        }

    private:
        // pseudo 문구면 바꾸지 않고 넣은 값의 끝 byte를 변환기에 알린다(다음 글자 조각의 "](" 와
        // URL 단어 경계가 값의 끝을 본다). kept를 그대로 돌려준다.
        bool Inserted(bool kept) noexcept {
            if (kept && pseudo_ != nullptr && output_.ByteCount() != 0) {
                const StringView shown = output_.View();
                pseudo_->FollowInserted(shown.Data()[shown.ByteCount() - 1]);
            }

            return kept;
        }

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

            auto found = resolver_.FindArgument(*format_, name, found_);
            if (!found) {
                error_ = found.Error();
            }

            return found;
        }

        // 방금 찾은 인자(found_)를 {Name}으로 넣은 결과의 끝소리를 기억한다.
        void Remember(TextJosaSound sound) noexcept {
            if (found_ < MaxTextArguments) {
                sounds_[found_] = sound;
                remembered_ |= uint64{1} << found_;
            }
        }

        // 방금 찾은 인자를 숫자로 넣었다(josa가 숫자를 읽는다 — 앞서 백분율로 넣은 기억을 지운다).
        void Forget() noexcept {
            if (found_ < MaxTextArguments) {
                remembered_ &= ~(uint64{1} << found_);
            }
        }

        bool Missing(StringView raw) noexcept {
            if (resolver_.diagnostics_.missingArguments == NumericLimits<uint64>::Max()) {
                error_ = ErrorCode::Overflow;
                return false;
            }

            ++resolver_.diagnostics_.missingArguments;
            return Keep(resolver_.Append(output_, raw));
        }

        // josa가 볼 인자(방금 찾은 found_) 값의 끝소리다(5.4절 "LZ4c 구현 규칙"·5.7절). 이
        // pattern에서 이미 넣은 Text·백분율·날짜면 그때 기억한 소리다. 아니면 숫자는 보이는 값을
        // 한국어로 읽고, Text·날짜는 {Name} 자리에 넣을 때와 같이 푼 결과(pseudo 포함)의 끝
        // 글자를 본다(판정용으로 한 번 더 푼다). 판정용 풀이는 진단에 세지 않고 관찰자에 알리지
        // 않는다(같은 값을 {Name} 자리에 넣을 때 센다). 작업량·깊이·출력 한도는 같은 규칙이다.
        // 푸는 데 실패하면 거짓이다(error_).
        bool Sound(const TextNode& value, TextJosaSound& sound) noexcept {
            if (found_ < MaxTextArguments && (remembered_ & (uint64{1} << found_)) != 0) {
                sound = sounds_[found_];
                return true;
            }

            if (value.kind == TextKind::Number) {
                sound = TextJosaSoundOfNumber(ResolveTextNumber(value));
                return true;
            }

            String shown(resolver_.allocator_);
            const TextResolveDiagnostics counted = resolver_.diagnostics_;
            const bool quiet = resolver_.quiet_;
            resolver_.quiet_ = true;
            const bool visited = Keep(resolver_.Visit(&value, shown, depth_ + 1));
            resolver_.quiet_ = quiet;
            resolver_.diagnostics_ = counted;
            if (!visited) {
                return false;
            }

            sound = TextJosaSoundOfText(shown.View());
            return true;
        }

        // 끝소리로 조사 쌍의 형태를 고른다. 정할 수 없으면(Other) 두 형태를 함께 쓴다(5.4절의 "그
        // 밖" 표기): 뒤 형태가 앞 형태의 끝이면 (앞 머리)뒤 꼴(예: (으)로), 아니면 앞(뒤) 꼴(예:
        // 을(를))이다.
        bool Josa(usize pair, TextJosaSound sound) noexcept {
            const TextJosaPair& forms = TextJosaPairs[pair];
            const StringView consonant = forms.consonant;
            const StringView vowel = forms.vowel;
            if (sound == TextJosaSound::Vowel ||
                (sound == TextJosaSound::Rieul && forms.rieulTakesVowel)) {
                return Keep(resolver_.Append(output_, vowel));
            }

            if (sound != TextJosaSound::Other) {
                return Keep(resolver_.Append(output_, consonant));
            }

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
        PseudoTextWriter* pseudo_;
        // select 값을 푼 문자열이다(고를 동안만 쓴다 — 고른 뒤 안쪽 select가 다시 쓴다).
        String selected_{resolver_.allocator_};
        ErrorCode error_ = ErrorCode::CapacityExceeded;
        // 마지막으로 찾은 인자의 Format 인자 색인이다(Find).
        usize found_ = 0;
        // 넣은 Text·백분율·날짜 인자의 끝소리다(인자 색인마다 — remembered_의 bit가 켜진 것만
        // 맞다).
        static_assert(MaxTextArguments <= 64, "remembered_ has one bit per argument");
        TextJosaSound sounds_[MaxTextArguments];
        uint64 remembered_ = 0;
    };

    TextResolver(Allocator& allocator, const TextContextData& context, TextResolveLimits limits,
                 TextResolveDiagnostics& diagnostics) noexcept
        : allocator_(allocator), context_(context), limits_(limits), remaining_(limits.maxWork),
          diagnostics_(diagnostics), rules_(context.rules), pseudo_(context.pseudo) {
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

    // 숫자를 문맥 언어 표기로 붙인다(CultureRules::FormatNumber — grouping이 거짓이면 묶음 없음).
    // 표기는 임시 String에 쓴 뒤 출력 한도·작업량을 지켜 붙인다. 임시 String은 기본 문구
    // allocator다(FormatNumber의 할당 실패는 Fatal이라 시험 override의 실패 주입을 받지 않게 —
    // 기본 allocator 실패는 어차피 Fatal이다, 4.8절).
    Result<void> AppendNumber(const TextNode& number, bool grouping, String& output) noexcept {
        String shown(DefaultTextAllocator());
        rules_.FormatNumber(ResolveTextNumber(number), grouping, shown);
        return Append(output, shown.View());
    }

    // 비율을 문맥 언어의 백분율로 붙인다(AppendNumber와 같은 임시 String).
    Result<void> AppendPercent(const TextNode& number, String& output) noexcept {
        String shown(DefaultTextAllocator());
        rules_.FormatPercent(ResolveTextNumber(number), shown);
        return Append(output, shown.View());
    }

    // 날짜·시각·기간·금액 인자를 문맥 언어 표기로 붙인다. 기간과 금액은 표기가 하나라 자리의
    // style을 보지 않는다(5.8절). skeleton은 style이 Skeleton일 때의 TextDateTimeSkeleton 번호다.
    Result<void> AppendMeasure(const TextNode& node, TextPatternValueStyle style, usize skeleton,
                               String& output) noexcept {
        if (node.kind == TextKind::DateTime) {
            return AppendDateTime(node, style, skeleton, output);
        }

        String shown(DefaultTextAllocator());
        if (node.kind == TextKind::Duration) {
            rules_.FormatDuration(TimeSpan::FromTicks(node.signedValue), shown);
        } else {
            rules_.FormatCurrency(node.currency, shown);
        }

        return Append(output, shown.View());
    }

    // 시간대까지 보이는 시각이다. 시간대가 없는 값은 그 표기가 스스로 Medium으로 쓴다(5.9절).
    void AppendZonedTime(const ShownTime& time, TextTimeStyle style, String& shown) noexcept {
        if (time.wallClock) {
            rules_.FormatTime(time.wall, style, shown);
        } else {
            rules_.FormatTime(time.wall, time.utcOffset, style, shown);
        }
    }

    // 날짜·시각 인자를 문맥 언어 표기로 붙인다(5.7절). 날짜·시각이 아닌 자리(plain·숫자)는 짧은
    // 날짜와 시각이다.
    Result<void> AppendDateTime(const TextNode& node, TextPatternValueStyle style, usize skeleton,
                                String& output) noexcept {
        const ShownTime time = ResolveShownTime(node);
        const DateTime wall = time.wall;
        String shown(DefaultTextAllocator());
        // 시간대를 말하지 않는 시각이 보이는지다(UTC로 물러났을 때 뒤에 " UTC"를 붙인다).
        bool timeShown = true;
        switch (style) {
        case TextPatternValueStyle::DateShort:
            rules_.FormatDate(wall, TextDateStyle::Short, shown);
            timeShown = false;
            break;
        case TextPatternValueStyle::DateMedium:
            rules_.FormatDate(wall, TextDateStyle::Medium, shown);
            timeShown = false;
            break;
        case TextPatternValueStyle::DateLong:
            rules_.FormatDate(wall, TextDateStyle::Long, shown);
            timeShown = false;
            break;
        case TextPatternValueStyle::DateFull:
            rules_.FormatDate(wall, TextDateStyle::Full, shown);
            timeShown = false;
            break;
        case TextPatternValueStyle::TimeShort:
            rules_.FormatTime(wall, TextTimeStyle::Short, shown);
            break;
        case TextPatternValueStyle::TimeMedium:
            rules_.FormatTime(wall, TextTimeStyle::Medium, shown);
            break;
        case TextPatternValueStyle::TimeLong:
            AppendZonedTime(time, TextTimeStyle::Long, shown);
            timeShown = false;
            break;
        case TextPatternValueStyle::TimeFull:
            AppendZonedTime(time, TextTimeStyle::Full, shown);
            timeShown = false;
            break;
        case TextPatternValueStyle::Skeleton:
            rules_.FormatSkeleton(wall, static_cast<TextDateTimeSkeleton>(skeleton), shown);
            timeShown = skeleton >= static_cast<usize>(FirstTimeSkeleton);
            break;
        case TextPatternValueStyle::Plain:
        case TextPatternValueStyle::Number:
        case TextPatternValueStyle::NumberUngrouped:
        case TextPatternValueStyle::Percent:
        case TextPatternValueStyle::Currency:
        case TextPatternValueStyle::Josa:
        case TextPatternValueStyle::Duration:
            rules_.FormatDate(wall, TextDateStyle::Short, shown);
            if (!shown.TryAppend(" ")) {
                platform::Fatal("Text date output could not be allocated");
            }

            rules_.FormatTime(wall, TextTimeStyle::Short, shown);
            break;
        }

        if (auto appended = Append(output, shown.View()); !appended) {
            return appended;
        }

        return time.shownInUtc && timeShown ? Append(output, " UTC") : Result<void>::Success();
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

            // 한 catalog 안에서 TextId는 하나다(Create가 정렬하고 중복을 거부하며, FromBinary는
            // 엄격 증가가 아닌 파일을 CorruptData로 거부한다).
            const usize index = algo::BinarySearch(catalog.ids.View(), node.id, GuidLess);
            if (index == algo::NotFound) {
                continue;
            }

            const CatalogSlot& slot = catalog.slots[index];
            if (slot.sourceRevision == node.sourceRevision) {
                // 고른 번역이 확정 전이면 센다(7.8절 — 앞 단계의 확정 번역이 가리면 세지 않는다).
                if (slot.unaccepted != 0) {
                    if (diagnostics_.unacceptedTranslations == NumericLimits<uint64>::Max()) {
                        return Result<StringView>::Failure(ErrorCode::Overflow);
                    }

                    ++diagnostics_.unacceptedTranslations;
                }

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
        if (context_.observer && !quiet_) {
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
    // pseudo가 있으면 글자 조각을 그 변환기로 바꾼다.
    Result<bool> RenderPattern(StringView text, const TextNode* format, String& output,
                               uint32 depth, PseudoTextWriter* pseudo = nullptr) noexcept {
        // 서식 읽기에 work를 부과한다: 검사 한 번과 출력 한 번. 고른 case는 중첩 깊이만큼 더 읽힐
        // 수 있으나 MaxTextFormatDepth로 묶인 상수 배다.
        if (text.ByteCount() > remaining_ / 2 || !Spend(text.ByteCount() * 2)) {
            return Result<bool>::Failure(ErrorCode::CapacityExceeded);
        }

        PatternRenderer renderer(*this, format, output, depth, pseudo);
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
        if (pseudo_ && source.kind == TextKind::Localized) {
            return AppendPseudo(source, format, output, depth, true);
        }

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

    // 대소문자를 바꾼 문구(CaseMap — 5.10절)를 output에 붙인다: 원본을 따로 풀고 문맥 언어의
    // 규칙으로 바꾼다. 원본 결과도 출력 한도를 지킨다.
    Result<void> AppendCaseMapped(const TextNode& node, String& output, uint32 depth) noexcept {
        String original(allocator_);
        if (auto visited = Visit(node.pattern, original, depth + 1); !visited) {
            return visited;
        }

        if (!Spend(original.ByteCount())) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        String shown(allocator_);
        auto mapped = node.upperCase ? rules_.TryToUpper(original.View(), shown)
                                     : rules_.TryToLower(original.View(), shown);
        if (!mapped) {
            return mapped;
        }

        return Append(output, shown.View());
    }

    // 서식이 아닌 번역 문구(메타데이터 — 6.2절) 하나를 output에 붙인다: 사슬의 번역(찾기·놓침
    // 셈은 서식 문구와 같다) 또는 원문을 글자 그대로다.
    Result<void> AppendLiteral(const TextNode& source, String& output) noexcept {
        bool translated = false;
        auto translation = Translate(source, translated);
        if (!translation) {
            return Result<void>::Failure(translation.Error());
        }

        const StringView text = translation.Value();
        if (!Spend(text.ByteCount())) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        return Append(output, text);
    }

    // pseudo 문구 하나(Localized 노드 — 8.5절)를 output에 붙인다: 서식이면 글자 조각만 바꿔 풀고
    // (문법이 틀린 데이터 문구와 서식이 아닌 문구는 원문 전체를 바꾼다), 그 결과를 [ 와 ! 채움·] 로
    // 감싼다. 빈 원문은 빈 결과다. pseudo 문맥은 사슬이 비어 있어 번역을 찾지 않는다.
    Result<void> AppendPseudo(const TextNode& source, const TextNode* format, String& output,
                              uint32 depth, bool pattern) noexcept {
        const StringView text = source.source.View();
        if (text.IsEmpty()) {
            return Result<void>::Success();
        }

        String unit(allocator_);
        bool rendered = false;
        if (pattern) {
            PseudoTextWriter writer;
            auto result = RenderPattern(text, format, unit, depth, &writer);
            if (!result) {
                return Result<void>::Failure(result.Error());
            }

            rendered = result.Value();
        }

        if (!rendered) {
            // 문법 검사는 출력 전이라 틀린 문구는 unit에 아무것도 내지 않았다.
            if (!Spend(text.ByteCount())) {
                return Result<void>::Failure(ErrorCode::CapacityExceeded);
            }

            PseudoTextWriter writer;
            if (auto transformed = writer.Transform(
                    text, [this, &unit](StringView piece) { return Append(unit, piece); });
                !transformed) {
                return transformed;
            }
        }

        // [ 본문 !…] 꼴이다. 글을 붙일 수 없는 첫 줄·끝 줄(코드 펜스·구분선·표 행)이면 대괄호 쪽을
        // 빈 줄로 떼어 새 문단으로 둔다(블록이 바뀌지 않게 — 8.5절).
        const StringView shown = unit.View();
        bool leading = false;
        const usize prefix = PseudoPrefixOffset(shown, leading);
        bool trailing = false;
        const usize suffix = PseudoSuffixOffset(shown, prefix, trailing);
        constexpr StringView Paragraph = "\n\n";
        if (auto appended = Append(output, shown.SliceBytes(0, prefix)); !appended) {
            return appended;
        }

        if (auto appended = Append(output, "["); !appended) {
            return appended;
        }

        if (leading) {
            if (auto appended = Append(output, Paragraph); !appended) {
                return appended;
            }
        }

        if (auto appended = Append(output, shown.SliceBytes(prefix, suffix - prefix)); !appended) {
            return appended;
        }

        if (trailing) {
            if (auto appended = Append(output, Paragraph); !appended) {
                return appended;
            }
        }

        constexpr StringView Padding = "!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!";
        for (usize left = PseudoPaddingCount(text); left != 0;) {
            const usize count = left < Padding.ByteCount() ? left : Padding.ByteCount();
            if (auto appended = Append(output, Padding.SliceBytes(0, count)); !appended) {
                return appended;
            }

            left -= count;
        }

        if (auto appended = Append(output, "]"); !appended) {
            return appended;
        }

        return Append(output, shown.SliceBytes(suffix, shown.ByteCount() - suffix));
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
        case TextKind::DateTime:
        case TextKind::Duration:
        case TextKind::Currency:
            return AppendMeasure(*node, TextPatternValueStyle::Plain, IndexNone, output);
        case TextKind::Localized:
            if (node->patternSyntax) {
                return AppendPattern(*node, nullptr, output, depth);
            }

            if (pseudo_) {
                return AppendPseudo(*node, nullptr, output, depth, false);
            }

            // 메타데이터 문구(6.2절)다: 번역 또는 원문을 글자 그대로 낸다.
            return AppendLiteral(*node, output);
        case TextKind::CaseMap:
            return AppendCaseMapped(*node, output, depth);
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

    // 인자를 찾는다. 없으면 nullptr이다. 찾으면 index에 그 인자의 색인을 쓴다.
    Result<const TextNode*> FindArgument(const TextNode& node, StringView name,
                                         usize& index) noexcept {
        for (usize position = 0; position < node.arguments.Size(); ++position) {
            if (!Spend(1)) {
                return Result<const TextNode*>::Failure(ErrorCode::CapacityExceeded);
            }
            const StringView candidate = node.arguments[position].name.View();
            if (candidate.ByteCount() != name.ByteCount()) {
                continue;
            }
            if (!Spend(name.ByteCount())) {
                return Result<const TextNode*>::Failure(ErrorCode::CapacityExceeded);
            }
            if (candidate == name) {
                index = position;
                return Result<const TextNode*>::Success(node.arguments[position].value);
            }
        }
        return Result<const TextNode*>::Success(nullptr);
    }

    Allocator& allocator_;
    const TextContextData& context_;
    TextResolveLimits limits_;
    uint64 remaining_;
    TextResolveDiagnostics& diagnostics_;
    // 숫자 표기·복수형 규칙이다(문맥의 것 — pseudo는 원문 언어 규칙).
    CultureRules rules_;
    // pseudo 문맥이면 참이다(select의 selector를 풀 동안만 끈다).
    bool pseudo_;
    // josa 판정용으로 인자를 푸는 동안 참이다(못 찾은 번역을 관찰자에 알리지 않는다).
    bool quiet_ = false;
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
