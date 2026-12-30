#include "LocalizationInternal.h"
#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/CodeTextId.h>
#include <Localization/Loc.h>
#include <Localization/LocalizationLog.h>
#include <Localization/TextWallClock.h>
#include <Platform/Memory.h>

namespace rocks::detail {

Result<void> RetainText(TextNode* node) noexcept {
    // intern 노드는 해제하지 않으므로 계수가 없다(게시 전에 정한 값이라 잠그지 않고 읽는다).
    if (node->interned) {
        return Result<void>::Success();
    }

    platform::LockGuard lock(node->gate);
    if (node->references == NumericLimits<uint64>::Max()) {
        return Result<void>::Failure(ErrorCode::Overflow);
    }
    ++node->references;
    return Result<void>::Success();
}

namespace {

void DropToQueue(TextNode* node, TextNode*& pending) noexcept {
    if (!node || node->interned) {
        return;
    }
    platform::LockGuard lock(node->gate);
    if (node->references == 0) {
        platform::Fatal("Text reference underflow");
    }
    if (--node->references == 0) {
        node->cleanupNext = pending;
        pending = node;
    }
}

} // namespace

void ReleaseText(TextNode* node) noexcept {
    TextNode* pending = nullptr;
    DropToQueue(node, pending);
    while (pending) {
        TextNode* current = pending;
        pending = current->cleanupNext;
        DropToQueue(current->pattern, pending);
        for (usize index = 0; index < current->arguments.Size(); ++index) {
            DropToQueue(current->arguments[index].value, pending);
        }
        // 자식 계수를 반환한 후 현재 노드의 이름/원문을 해제한다. 어떤 node gate도 잡고 있지 않다.
        // shared child는 마지막 parent만 큐에 넣으므로 DAG에서도 한 번만 파괴된다.
        Allocator* allocator = current->allocator;
        NoteTextObjectDestroyed(*allocator);
        DestroyAt(current);
        if (!allocator->Deallocate(current)) {
            platform::Fatal("Text allocation ownership mismatch");
        }
    }
}

bool IsArgumentName(StringView name) noexcept {
    if (name.IsEmpty() || name.ByteCount() > MaxTextArgumentNameBytes ||
        !IsTextPatternUpper(name.Data()[0])) {
        return false;
    }

    for (usize index = 1; index < name.ByteCount(); ++index) {
        const char value = name.Data()[index];
        if (!IsTextPatternWordCharacter(value) || value == '_') {
            return false;
        }
    }

    return true;
}

namespace {

// 부호 없는 정수의 10진 표기를 buffer 끝에서부터 쓰고 시작 위치를 돌려준다.
constexpr usize DecimalBufferBytes = 21;

usize WriteDecimal(char (&buffer)[DecimalBufferBytes], uint64 magnitude, bool negative) noexcept {
    usize offset = DecimalBufferBytes;
    do {
        buffer[--offset] = static_cast<char>('0' + magnitude % 10);
        magnitude /= 10;
    } while (magnitude != 0);
    if (negative) {
        buffer[--offset] = '-';
    }

    return offset;
}

// 실수 표기의 최대 byte 수다(StringBuilder 기본 실수 표기 — 최단 왕복 표기의 가장 긴 형태보다
// 넉넉함).
constexpr usize RealTextBytes = 64;

} // namespace

// 노드 하나를 문구 allocator에 만든다. 기본 문구 allocator는 실패하면 Fatal이므로, 실패는 시험이
// ScopedTextAllocatorOverride로 바꾼 동안에만 돌아온다.
Result<TextNode*> NewTextNode(TextKind kind) noexcept {
    Allocator& allocator = CurrentTextAllocator();
    auto memory = allocator.Allocate(sizeof(TextNode), alignof(TextNode));
    if (!memory) {
        return Result<TextNode*>::Failure(memory.Error());
    }
    if (!memory.Value()) {
        platform::Fatal("Allocator returned null Text node");
    }
    NoteTextObjectCreated(allocator);
    return Result<TextNode*>::Success(InitializeAt<TextNode>(memory.Value(), allocator, kind));
}

// 원문을 가진 노드를 만든다. source는 검사를 마친 값이다. 실패(시험 override 동안의 할당 실패)는
// 그 오류다.
Result<TextNode*> NewTextSourceNode(TextKind kind, StringView source) noexcept {
    auto allocation = NewTextNode(kind);
    if (!allocation) {
        return allocation;
    }

    TextNode* node = allocation.Value();
    auto copied = node->source.TryAssign(source);
    if (!copied) {
        ReleaseText(node);
        return Result<TextNode*>::Failure(copied.Error());
    }

    return Result<TextNode*>::Success(node);
}

// kind는 Integer(Text::Integer — ASCII 표기) 또는 Number(서식 숫자 인자)다.
Result<TextNode*> NewSignedTextNode(int64 value, TextKind kind) noexcept {
    char buffer[DecimalBufferBytes];
    // 최소 음수에 직접 부호를 반전하지 않아 signed overflow를 피한다.
    const uint64 magnitude =
        value < 0 ? static_cast<uint64>(-(value + 1)) + 1 : static_cast<uint64>(value);
    const usize offset = WriteDecimal(buffer, magnitude, value < 0);
    auto created =
        NewTextSourceNode(kind, StringView(buffer + offset, DecimalBufferBytes - offset));
    if (created) {
        created.Value()->numberKind = TextNumberKind::Signed;
        created.Value()->signedValue = value;
    }

    return created;
}

Result<TextNode*> NewUnsignedTextNode(uint64 value) noexcept {
    char buffer[DecimalBufferBytes];
    const usize offset = WriteDecimal(buffer, value, false);
    auto created = NewTextSourceNode(TextKind::Number,
                                     StringView(buffer + offset, DecimalBufferBytes - offset));
    if (created) {
        created.Value()->numberKind = TextNumberKind::Unsigned;
        created.Value()->unsignedValue = value;
    }

    return created;
}

Result<TextNode*> NewRealTextNode(double value) noexcept {
    char storage[RealTextBytes];
    FixedStringBuilder text{Span<char>(storage)};
    if (auto formatted = text.TryAppendFormat("{}", value); !formatted) {
        platform::Fatal("Text real argument could not be formatted");
    }

    auto created = NewTextSourceNode(TextKind::Number, text.View());
    if (created) {
        created.Value()->numberKind = TextNumberKind::Real;
        created.Value()->realValue = value;
    }

    return created;
}

Result<TextNode*> NewDateTimeTextNode(int64 ticks, bool wallClock) noexcept {
    auto created = NewTextNode(TextKind::DateTime);
    if (created) {
        created.Value()->signedValue = ticks;
        created.Value()->wallClock = wallClock;
    }

    return created;
}

Result<TextNode*> NewDurationTextNode(int64 ticks) noexcept {
    auto created = NewTextNode(TextKind::Duration);
    if (created) {
        created.Value()->signedValue = ticks;
    }

    return created;
}

Result<TextNode*> NewCurrencyTextNode(const TextCurrency& amount) noexcept {
    auto created = NewTextNode(TextKind::Currency);
    if (created) {
        created.Value()->currency = amount;
    }

    return created;
}

Result<TextNode*> NewCaseMapTextNode(TextNode& source, bool upperCase) noexcept {
    auto created = NewTextNode(TextKind::CaseMap);
    if (!created) {
        return created;
    }

    if (!RetainText(&source)) {
        platform::Fatal("Text reference count overflow");
    }

    created.Value()->pattern = &source;
    created.Value()->upperCase = upperCase;
    return created;
}

} // namespace rocks::detail

namespace rocks {
namespace {

Result<void> CheckSource(StringView source, TextCreateLimits limits) noexcept {
    if (limits.maxSourceBytes > MaxTextSourceBytes || limits.maxArguments > MaxTextArguments) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }
    if (source.ByteCount() > limits.maxSourceBytes) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }
    return source.ValidateUtf8();
}

} // namespace

TextArgumentValue::TextArgumentValue(const DateTime& utc) noexcept
    : kind_(Kind::UtcTime), signed_(utc.Ticks()) {
}

TextArgumentValue::TextArgumentValue(const TextWallClock& wall) noexcept
    : kind_(Kind::WallTime), signed_(wall.time.Ticks()) {
}

TextArgumentValue::TextArgumentValue(const TimeSpan& span) noexcept
    : kind_(Kind::Duration), signed_(span.Ticks()) {
}

Text::Text(Text&& other) noexcept : node_(other.node_) {
    other.node_ = nullptr;
}

Text& Text::operator=(Text&& other) noexcept {
    if (this != &other) {
        detail::TextNode* previous = node_;
        node_ = other.node_;
        other.node_ = nullptr;
        detail::ReleaseText(previous);
    }
    return *this;
}

Text::~Text() noexcept {
    Reset();
}

void Text::Reset() noexcept {
    detail::TextNode* previous = node_;
    node_ = nullptr;
    detail::ReleaseText(previous);
}

bool Text::IsValid() const noexcept {
    return node_ != nullptr;
}

Text Text::Clone() const noexcept {
    if (!node_) {
        return Text();
    }

    if (!detail::RetainText(node_)) {
        platform::Fatal("Text reference count overflow");
    }

    return Text(node_);
}

Text Text::FromValue(StringView value) noexcept {
    if (value.ByteCount() > MaxTextSourceBytes) {
        platform::Fatal("Text::FromValue received more than MaxTextSourceBytes");
    }

    if (!value.ValidateUtf8()) {
        platform::Fatal("Text::FromValue received invalid UTF-8");
    }

    auto created = detail::NewTextSourceNode(detail::TextKind::Invariant, value);
    return created ? Text(created.Value()) : Text();
}

Result<Text> Text::Localized(TextId id, uint64 sourceRevision, StringView fallback,
                             TextCreateLimits limits) noexcept {
    if (id == TextId{} || sourceRevision == 0) {
        return Result<Text>::Failure(ErrorCode::InvalidArgument);
    }

    auto valid = CheckSource(fallback, limits);
    if (!valid) {
        return Result<Text>::Failure(valid.Error());
    }

    auto created = detail::NewTextSourceNode(detail::TextKind::Localized, fallback);
    if (!created) {
        return Result<Text>::Failure(created.Error());
    }

    // 아직 외부에 게시하지 않은 단독 소유 노드의 초기화만 변경한다.
    created.Value()->patternSyntax = true;
    created.Value()->id = id;
    created.Value()->sourceRevision = sourceRevision;
    return Result<Text>::Success(Text(created.Value()));
}

Result<Text> Text::Metadata(TextId id, StringView source) noexcept {
    if (id == TextId{} || source.IsEmpty()) {
        return Result<Text>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto valid = CheckSource(source, {}); !valid) {
        return Result<Text>::Failure(valid.Error());
    }

    auto created = detail::NewTextSourceNode(detail::TextKind::Localized, source);
    if (!created) {
        return Result<Text>::Failure(created.Error());
    }

    // 패턴 표지가 꺼진 Localized가 메타데이터 문구다(게시 전 단독 소유 노드의 초기화).
    created.Value()->id = id;
    created.Value()->sourceRevision = CodeTextSourceRevision(source);
    return Result<Text>::Success(Text(created.Value()));
}

Result<Text> Text::CodeLiteral(StringView key, StringView storedSource,
                               TextCreateLimits limits) noexcept {
    if (!IsValidTextKey(key)) {
        return Result<Text>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto valid = CheckSource(storedSource, limits); !valid) {
        return Result<Text>::Failure(valid.Error());
    }

    // 이 프로세스가 이미 바꾼 Loc이면 그 intern 노드다(할당 없음 — 4.4절).
    if (detail::TextNode* interned = detail::FindInternedCodeText(key)) {
        return Result<Text>::Success(Text(interned));
    }

    // 등록부의 지금 원문, 없으면 저장된 원문이다. 같은 키는 한 번만 알린다(로드마다 쌓이지 않게).
    // 등록부를 채운 뒤에도 없으면 코드에서 지운 문구라 Error, 원문 언어 데이터를 아직 읽지 않았으면
    // Warning이다(4.9절).
    String registered(detail::DefaultTextAllocator());
    const detail::CodeTextLookup lookup = detail::FindRegisteredCodeText(key, registered);
    if (lookup.firstMiss && lookup.loaded) {
        Log::Error(LogLocalization,
                   "Code text '{Key}' is not in the code text registry (removed from code?); "
                   "showing the source stored with the value",
                   key);
    } else if (lookup.firstMiss) {
        Log::Warning(LogLocalization,
                     "Code text '{Key}' was read before the source-language data was loaded; "
                     "showing the source stored with the value",
                     key);
    }

    return NewCodeText(key, lookup.found ? registered.View() : storedSource);
}

Result<Text> Text::NewCodeText(StringView key, StringView source) noexcept {
    auto created = detail::NewTextSourceNode(detail::TextKind::Localized, source);
    if (!created) {
        return Result<Text>::Failure(created.Error());
    }

    Text owned(created.Value());
    if (auto copied = owned.node_->key.TryAssign(key); !copied) {
        return Result<Text>::Failure(copied.Error());
    }

    owned.node_->patternSyntax = true;
    owned.node_->codeLiteral = true;
    owned.node_->id = CodeKeyTextId(key);
    owned.node_->sourceRevision = CodeTextSourceRevision(source);
    return Result<Text>::Success(Move(owned));
}

Result<Text> Text::ScriptCode(StringView key, StringView source) noexcept {
    // 스크립트 컴파일러(S0430)와 등록부(SetCodeTextRegistry)와 같은 규칙이다. 링크가 바이트코드를
    // 믿지 않고 다시 부른다.
    if (!IsValidTextKey(key) || source.IsEmpty() || source.ByteCount() > MaxTextLiteralBytes ||
        platform::FindByte(source.Data(), '\0', source.ByteCount())) {
        return Result<Text>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto valid = source.ValidateUtf8(); !valid) {
        return Result<Text>::Failure(valid.Error());
    }

    detail::TextPatternArgumentSet parsed;
    if (CheckTextPattern(source, parsed).Failed()) {
        return Result<Text>::Failure(ErrorCode::InvalidArgument);
    }

    return NewCodeText(key, source);
}

Result<Text> Text::FindCodeText(StringView key) noexcept {
    if (!IsValidTextKey(key)) {
        return Result<Text>::Failure(ErrorCode::InvalidArgument);
    }

    if (detail::TextNode* interned = detail::FindInternedCodeText(key)) {
        return Result<Text>::Success(Text(interned));
    }

    String registered(detail::DefaultTextAllocator());
    const detail::CodeTextLookup lookup = detail::FindRegisteredCodeText(key, registered, false);
    if (!lookup.found) {
        return Result<Text>::Failure(ErrorCode::NotFound);
    }

    return NewCodeText(key, registered.View());
}

Text Text::Integer(int64 value) noexcept {
    auto created = detail::NewSignedTextNode(value, detail::TextKind::Integer);
    return created ? Text(created.Value()) : Text();
}

Text Text::Format(const Text& pattern, Span<const TextArgument> arguments) noexcept {
    // 계약 검사다(Release만 Error 로그를 남기고 계속한다 — Docs/Design/Localization 4.6절 "LZ21b
    // 구현 규칙"). 할당 전에 모두 본다.
    if (!pattern.node_) {
        detail::ReportTextContract("Text::Format received an empty pattern");
        return Text();
    }

    if (arguments.Size() > MaxTextArguments) {
        detail::ReportTextContract("Text::Format received more than MaxTextArguments arguments");
        return pattern.Clone();
    }

    for (usize index = 0; index < arguments.Size(); ++index) {
        const TextArgument& argument = arguments[index];
        if (!detail::IsArgumentName(argument.name)) {
            detail::ReportTextContract("Text::Format received an invalid argument name");
            return pattern.Clone();
        }

        if (argument.value.kind_ == TextArgumentValue::Kind::Text &&
            (!argument.value.text_ || !argument.value.text_->node_)) {
            // 계속하면 아래에서 빈 글자를 넣는다.
            detail::ReportTextContract("Text::Format received an empty Text argument");
        }

        for (usize prior = 0; prior < index; ++prior) {
            if (arguments[prior].name == argument.name) {
                detail::ReportTextContract("Text::Format received a duplicate argument name");
                return pattern.Clone();
            }
        }
    }

    // 인자마다 넘긴 값의 종류다(Text·코드 문구는 Text, 정수·실수는 Number, 시각은 DateTime,
    // 기간은 Duration, 금액은 Currency).
    TextArgumentUse provided[MaxTextArguments];
    for (usize index = 0; index < arguments.Size(); ++index) {
        switch (arguments[index].value.kind_) {
        case TextArgumentValue::Kind::Text:
        case TextArgumentValue::Kind::Literal:
            provided[index] = TextArgumentUse::Text;
            break;
        case TextArgumentValue::Kind::SignedInteger:
        case TextArgumentValue::Kind::UnsignedInteger:
        case TextArgumentValue::Kind::Real:
            provided[index] = TextArgumentUse::Number;
            break;
        case TextArgumentValue::Kind::UtcTime:
        case TextArgumentValue::Kind::WallTime:
            provided[index] = TextArgumentUse::DateTime;
            break;
        case TextArgumentValue::Kind::Duration:
            provided[index] = TextArgumentUse::Duration;
            break;
        case TextArgumentValue::Kind::Currency:
            provided[index] = TextArgumentUse::Currency;
            break;
        }
    }

    // 계속하는 처리에서 빼고 만들 인자다(pattern이 쓰지 않는 것).
    bool dropped[MaxTextArguments] = {};
    if (!detail::FormatArgumentsMatchPattern(
            *pattern.node_, arguments, Span<const TextArgumentUse>(provided, arguments.Size()),
            Span<bool>(dropped, arguments.Size()))) {
        // 불일치다(이미 알렸다). pattern 그대로 보인다.
        return pattern.Clone();
    }

    auto allocation = detail::NewTextNode(detail::TextKind::Format);
    if (!allocation) {
        return Text();
    }

    // owned가 노드 하나의 참조를 가진다. 중간 실패(시험 override의 할당 실패)는 owned 소멸로 이미
    // 이어 붙인 자식까지 함께 반환한다.
    Text owned(allocation.Value());
    if (!detail::RetainText(pattern.node_)) {
        platform::Fatal("Text reference count overflow");
    }

    owned.node_->pattern = pattern.node_;
    if (!owned.node_->arguments.TryReserve(arguments.Size())) {
        return Text();
    }

    for (usize index = 0; index < arguments.Size(); ++index) {
        if (dropped[index]) {
            continue;
        }

        const TextArgument& argument = arguments[index];
        auto added = owned.node_->arguments.TryEmplaceBack(*owned.node_->allocator);
        if (!added) {
            return Text();
        }

        if (!added.Value()->name.TryAssign(argument.name)) {
            return Text();
        }

        detail::TextNode* value = nullptr;
        if (argument.value.kind_ == TextArgumentValue::Kind::Literal) {
            // intern 노드라 계수가 없다(부모가 놓아도 해제하지 않는다).
            Text literal = detail::InternTextLiteral(argument.value.literalKey_,
                                                     argument.value.literalSource_);
            value = literal.node_;
        } else if (argument.value.kind_ == TextArgumentValue::Kind::Text) {
            // 빈 Text 인자는 빈 글자다(계속하는 처리 — 위에서 알렸다).
            const bool given = argument.value.text_ && argument.value.text_->node_;
            const Text blank = given ? Text() : Text::FromValue(StringView());
            value = given ? argument.value.text_->node_ : blank.node_;
            if (!value) {
                return Text();
            }

            if (!detail::RetainText(value)) {
                platform::Fatal("Text reference count overflow");
            }
        } else if (argument.value.kind_ == TextArgumentValue::Kind::UtcTime ||
                   argument.value.kind_ == TextArgumentValue::Kind::WallTime) {
            auto made = detail::NewDateTimeTextNode(
                argument.value.signed_, argument.value.kind_ == TextArgumentValue::Kind::WallTime);
            if (!made) {
                return Text();
            }

            value = made.Value();
        } else if (argument.value.kind_ == TextArgumentValue::Kind::Duration ||
                   argument.value.kind_ == TextArgumentValue::Kind::Currency) {
            auto made = argument.value.kind_ == TextArgumentValue::Kind::Duration
                            ? detail::NewDurationTextNode(argument.value.signed_)
                            : detail::NewCurrencyTextNode(argument.value.currency_);
            if (!made) {
                return Text();
            }

            value = made.Value();
        } else {
            auto made =
                argument.value.kind_ == TextArgumentValue::Kind::SignedInteger
                    ? detail::NewSignedTextNode(argument.value.signed_, detail::TextKind::Number)
                : argument.value.kind_ == TextArgumentValue::Kind::UnsignedInteger
                    ? detail::NewUnsignedTextNode(argument.value.unsigned_)
                    : detail::NewRealTextNode(argument.value.real_);
            if (!made) {
                return Text();
            }

            value = made.Value();
        }

        added.Value()->value = value;
    }

    return owned;
}

Text Text::ToUpper() const noexcept {
    return MapCase(true);
}

Text Text::ToLower() const noexcept {
    return MapCase(false);
}

Text Text::MapCase(bool upperCase) const noexcept {
    if (IsEmpty()) {
        return Clone();
    }

    auto created = detail::NewCaseMapTextNode(*node_, upperCase);
    return created ? Text(created.Value()) : Text();
}

Result<void> Text::TryGetPersistentForm(TextPersistentView& out) const noexcept {
    if (!node_) {
        out = TextPersistentView{};
        return Result<void>::Success();
    }

    // 게시된 노드는 불변이므로 잠그지 않고 읽는다.
    switch (node_->kind) {
    case detail::TextKind::Invariant:
        out = TextPersistentView{TextPersistentForm::Invariant, node_->source.View(), TextId{}, 0};
        return Result<void>::Success();
    case detail::TextKind::Localized:
        // 메타데이터 문구(패턴 표지 없음 — 6.2절)는 저장하지 않는다. Localized로 읽으면 패턴
        // 문구가 되어 다른 값이다.
        if (!node_->patternSyntax) {
            break;
        }

        out = TextPersistentView{node_->codeLiteral ? TextPersistentForm::CodeLiteral
                                                    : TextPersistentForm::Localized,
                                 node_->source.View(), node_->id, node_->sourceRevision,
                                 node_->codeLiteral ? node_->key.View() : StringView()};
        return Result<void>::Success();
    case detail::TextKind::Format:
    case detail::TextKind::Integer:
    case detail::TextKind::Number:
    case detail::TextKind::DateTime:
    case detail::TextKind::Duration:
    case detail::TextKind::Currency:
    case detail::TextKind::CaseMap:
        break;
    }

    return Result<void>::Failure(ErrorCode::Unsupported);
}

namespace {

// 대소문자를 바꾼 문구를 벗긴 원본 노드다(빈 Text면 null). 게시된 노드는 불변이므로 잠그지 않고
// 읽는다.
const detail::TextNode* UncasedTextNode(const detail::TextNode* node) noexcept {
    while (node != nullptr && node->kind == detail::TextKind::CaseMap) {
        node = node->pattern;
    }

    return node;
}

} // namespace

StringView Text::SourcePattern() const noexcept {
    const detail::TextNode* node = UncasedTextNode(node_);
    if (!node) {
        return StringView();
    }

    // Format의 pattern은 원문 문구(Invariant·Localized)만 받으므로 한 단계만 내려간다.
    switch (node->kind) {
    case detail::TextKind::Invariant:
    case detail::TextKind::Localized:
        return node->source.View();
    case detail::TextKind::Format:
        return node->pattern != nullptr ? node->pattern->source.View() : StringView();
    case detail::TextKind::Integer:
    case detail::TextKind::Number:
    case detail::TextKind::DateTime:
    case detail::TextKind::Duration:
    case detail::TextKind::Currency:
    case detail::TextKind::CaseMap:
        break;
    }

    return StringView();
}

bool Text::IsEmpty() const noexcept {
    const detail::TextNode* node = UncasedTextNode(node_);
    return node == nullptr ||
           (node->kind == detail::TextKind::Invariant && node->source.View().IsEmpty());
}

namespace {

// IsIdentical의 예산이다(노드 방문 + 비교 byte — ResolveText의 work와 같은 단위).
struct CompareBudget {
    uint32 maxDepth = 0;
    uint64 remaining = 0;

    bool Spend(uint64 amount) noexcept {
        if (amount > remaining) {
            return false;
        }

        remaining -= amount;
        return true;
    }
};

// 두 숫자 인자의 종류와 값이 같은지 본다(저장 byte와 같은 기준 — 실수는 비트). 종류가 다르면
// 표기가 같아도 다르다.
bool SameNumber(const detail::TextNode& left, const detail::TextNode& right) noexcept {
    if (left.numberKind != right.numberKind) {
        return false;
    }

    switch (left.numberKind) {
    case detail::TextNumberKind::Signed:
        return left.signedValue == right.signedValue;
    case detail::TextNumberKind::Unsigned:
        return left.unsignedValue == right.unsignedValue;
    case detail::TextNumberKind::Real:
        return platform::BitCast<uint64>(left.realValue) ==
               platform::BitCast<uint64>(right.realValue);
    }

    return false;
}

// 두 금액 인자가 같은지 본다(저장 byte와 같은 기준 — 만든 방법·코드·값, 실수는 비트).
bool SameCurrency(const TextCurrency& left, const TextCurrency& right) noexcept {
    return left.IsMinorUnits() == right.IsMinorUnits() && left.Code() == right.Code() &&
           left.UnitDigits() == right.UnitDigits() && left.MinorUnits() == right.MinorUnits() &&
           platform::BitCast<uint64>(left.Amount()) == platform::BitCast<uint64>(right.Amount());
}

// 두 노드의 이력 구조가 같은지 본다(Text::IsIdentical). 예산을 넘으면 다르다로 답한다. 깊이는
// maxDepth(64 이하)로 막히므로 재귀 깊이도 그만큼이다.
bool SameNode(const detail::TextNode& left, const detail::TextNode& right, uint32 depth,
              CompareBudget& budget) noexcept {
    if (&left == &right) {
        return true;
    }

    if (depth > budget.maxDepth || !budget.Spend(1)) {
        return false;
    }

    if (left.kind != right.kind || left.codeLiteral != right.codeLiteral ||
        left.patternSyntax != right.patternSyntax || left.id != right.id ||
        left.sourceRevision != right.sourceRevision ||
        left.arguments.Size() != right.arguments.Size() ||
        (left.pattern == nullptr) != (right.pattern == nullptr)) {
        return false;
    }

    if (left.kind == detail::TextKind::Number && !SameNumber(left, right)) {
        return false;
    }

    if (left.kind == detail::TextKind::DateTime &&
        (left.signedValue != right.signedValue || left.wallClock != right.wallClock)) {
        return false;
    }

    if (left.upperCase != right.upperCase) {
        return false;
    }

    if (left.kind == detail::TextKind::Duration && left.signedValue != right.signedValue) {
        return false;
    }

    if (left.kind == detail::TextKind::Currency && !SameCurrency(left.currency, right.currency)) {
        return false;
    }

    const StringView leftSource = left.source.View();
    if (!budget.Spend(leftSource.ByteCount()) || leftSource != right.source.View()) {
        return false;
    }

    if (left.pattern && !SameNode(*left.pattern, *right.pattern, depth + 1, budget)) {
        return false;
    }

    for (usize index = 0; index < left.arguments.Size(); ++index) {
        const detail::TextArgumentData& leftArgument = left.arguments[index];
        const detail::TextArgumentData& rightArgument = right.arguments[index];
        const StringView name = leftArgument.name.View();
        if (!budget.Spend(name.ByteCount()) || name != rightArgument.name.View() ||
            !SameNode(*leftArgument.value, *rightArgument.value, depth + 1, budget)) {
            return false;
        }
    }

    return true;
}

} // namespace

bool Text::IsIdentical(const Text& other, TextResolveLimits limits) const noexcept {
    if (node_ == other.node_) {
        return true;
    }

    if (!node_ || !other.node_ || limits.maxDepth > 64) {
        return false;
    }

    CompareBudget budget{limits.maxDepth, limits.maxWork};
    return SameNode(*node_, *other.node_, 1, budget);
}

} // namespace rocks
