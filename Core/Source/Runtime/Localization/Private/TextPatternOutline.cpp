#include <Localization/TextPatternOutline.h>

#include <Localization/TextMemory.h>

namespace rocks {

namespace {

// 검사 모드 파서의 처리기다: 인자는 기본 인자 모음이 모으고, 선택 hook이 값 자리와 선택 인자를
// 목록에 붙인다. 할당 실패는 error에 남기고 파서를 멈춘다(Stopped).
struct OutlineCollector : detail::TextPatternArgumentSet {
    Array<TextPatternOutline::Value>* values = nullptr;
    Array<TextPatternOutline::Choice>* choices = nullptr;
    Array<TextPatternOutline::Selector>* selectors = nullptr;
    ErrorCode error = ErrorCode::None;

    bool OnCheckedValue(StringView name, TextPatternValueStyle style, usize offset) noexcept {
        if (auto pushed = values->TryPushBack(TextPatternOutline::Value{name, style, offset});
            !pushed) {
            error = pushed.Error();
            return false;
        }

        return true;
    }

    bool OnCheckedChoice(StringView name, TextPatternChoice kind, const TextPatternCase* cases,
                         usize count, usize offset) noexcept {
        const usize first = selectors->Size();
        for (usize index = 0; index < count; ++index) {
            const TextPatternCase& entry = cases[index];
            if (auto pushed = selectors->TryPushBack(TextPatternOutline::Selector{
                    entry.exact ? StringView() : entry.Selector(), entry.exact, entry.exactValue});
                !pushed) {
                error = pushed.Error();
                return false;
            }
        }

        if (auto pushed =
                choices->TryPushBack(TextPatternOutline::Choice{name, kind, offset, first, count});
            !pushed) {
            error = pushed.Error();
            return false;
        }

        return true;
    }
};

// 시그니처가 어긋나면 파서의 선택 hook이 조용히 빠지므로(TextPattern.h) 여기서 맞는지 본다.
static_assert(requires(OutlineCollector& collector, StringView name, TextPatternValueStyle style,
                       TextPatternChoice kind, const TextPatternCase* cases, usize count,
                       usize offset) {
    collector.OnCheckedValue(name, style, offset);
    collector.OnCheckedChoice(name, kind, cases, count, offset);
});

} // namespace

TextPatternOutline::TextPatternOutline() noexcept
    : arguments_(TextAllocator()), values_(TextAllocator()), choices_(TextAllocator()),
      selectors_(TextAllocator()) {
}

void TextPatternOutline::Clear() noexcept {
    arguments_.Clear();
    values_.Clear();
    choices_.Clear();
    selectors_.Clear();
    literalChars_ = 0;
}

Result<TextPatternFailure> TextPatternOutline::Read(StringView pattern) noexcept {
    Clear();
    OutlineCollector collector;
    collector.values = &values_;
    collector.choices = &choices_;
    collector.selectors = &selectors_;
    detail::TextPatternParser<OutlineCollector> parser(pattern, collector, false, true);
    usize chars = 0;
    const TextPatternFailure failure = parser.Run(chars);
    if (collector.error != ErrorCode::None) {
        Clear();
        return Result<TextPatternFailure>::Failure(collector.error);
    }

    if (failure.Failed()) {
        Clear();
        return Result<TextPatternFailure>::Success(failure);
    }

    if (auto reserved = arguments_.TryReserve(collector.count); !reserved) {
        Clear();
        return Result<TextPatternFailure>::Failure(reserved.Error());
    }

    for (uint32 index = 0; index < collector.count; ++index) {
        (void)arguments_.TryPushBack(Argument{collector.Name(index), collector.Use(index)});
    }

    literalChars_ = chars;
    return Result<TextPatternFailure>::Success(failure);
}

Span<const TextPatternOutline::Argument> TextPatternOutline::Arguments() const noexcept {
    return arguments_.View();
}

Span<const TextPatternOutline::Value> TextPatternOutline::Values() const noexcept {
    return values_.View();
}

Span<const TextPatternOutline::Choice> TextPatternOutline::Choices() const noexcept {
    return choices_.View();
}

Span<const TextPatternOutline::Selector>
TextPatternOutline::Selectors(const Choice& choice) const noexcept {
    // 이 객체의 최신 Choices()가 아닌 choice는 범위 밖일 수 있다 — Slice가 Fatal로 막는다.
    return selectors_.View().Slice(choice.firstSelector, choice.selectorCount);
}

const TextPatternOutline::Argument*
TextPatternOutline::FindArgument(StringView name) const noexcept {
    for (const Argument& argument : arguments_) {
        if (argument.name == name) {
            return &argument;
        }
    }

    return nullptr;
}

bool TextPatternOutline::UsesJosa() const noexcept {
    for (const Value& value : values_) {
        if (value.style == TextPatternValueStyle::Josa) {
            return true;
        }
    }

    return false;
}

} // namespace rocks
